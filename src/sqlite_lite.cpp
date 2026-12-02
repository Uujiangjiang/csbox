// CS Box C++ 版 · SQLite 只读读取器实现
//
// 只解析读路径。文件布局（全部大端）：
//
//   文件头 100 字节
//     16  page_size(2)      1 表示 65536
//     20  reserved(1)
//     28  page_count(4)
//     56  encoding(4)       1=UTF-8 2=UTF-16le 3=UTF-16be
//
//   页
//     1 号页固定是 sqlite_master 的根
//     页头   leaf(13/10) 8 字节 / interior(5/2) 12 字节
//       [0] type  [1] first_freeblock(2)  [3] cell_count(2)
//       [5] cell_content_start(2)  [7] fragmented(1)
//       interior 另有 [8] 最右子页号(4)
//     紧跟页头是 cell_count 个 2 字节指针
//
//   表 leaf cell：varint payload_len + varint rowid + payload
//   表 interior cell：4 字节子页号 + varint rowid
//
//   payload 超过阈值就溢出到后续页链：
//     usable = page_size - reserved
//     X      = usable - 35
//     payload_len <= X  全在本地
//     否则本地 M = ((usable - 12) * 32 / 255) - 23，
//          本地存 M + (payload_len - M) % (usable - 4) 字节，
//          剩下按 (usable - 4) 一页沿链走
//
//   record：varint header_len(含自身) + 每列一个 varint serial type + body
//     0        NULL          1..6  int 1/2/3/4/6/8 字节
//     7        float64       8/9   int 常量 0 / 1
//     10/11    保留
//     >=12 偶  blob  ((N-12)/2)
//     >=13 奇  text  ((N-13)/2)
//
// WAL（-wal）叠加：32 字节头的 [8] 是 page_size；帧从 32 开始，每帧 24+page_size。
// 帧头 [0] 页号、[4] 提交后的页数、[8]/[12] salt、[16]/[20] 校验和。
// salt 与 WAL 头不一致的帧作废；只应用到最后一个「提交帧」（页数 != 0）为止。

#include "sqlite_lite.h"
#include "base.h"
#include "wmcred.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

namespace csbox {
namespace sqlite {

// ------------------------------------------------------------------ 大端读取

static uint32_t rd_be16(const uint8_t* p)
{
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}

static uint32_t rd_be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

// 大端有符号 n 字节（n = 1..8）
static int64_t rd_be_signed(const uint8_t* p, int n)
{
    if (n <= 0) return 0;
    if (n >= 8) return (int64_t)rd_be32(p) << 32 | (int64_t)rd_be32(p + 4);

    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v = (v << 8) | p[i];
    uint64_t sign = 1ULL << (n * 8 - 1);
    if (v & sign) v |= ~((sign << 1) - 1);
    return (int64_t)v;
}

static double rd_be_f64(const uint8_t* p)
{
    uint64_t u = 0;
    for (int i = 0; i < 8; ++i) u = (u << 8) | p[i];
    double d = 0.0;
    std::memcpy(&d, &u, 8);
    return d;
}

// SQLite varint：最多 9 字节，大端 7 位一组，第 9 字节吃满 8 位。
// 解析失败时 used 置 0。
static uint64_t rd_varint(const uint8_t* p, size_t avail, size_t& used)
{
    used = 0;
    if (avail == 0) return 0;

    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
    {
        if ((size_t)i >= avail) return 0;
        uint8_t b = p[i];
        v = (v << 7) | (uint64_t)(b & 0x7F);
        if ((b & 0x80) == 0) { used = (size_t)i + 1; return v; }
    }
    if (avail < 9) return 0;
    v = (v << 8) | (uint64_t)p[8];
    used = 9;
    return v;
}

// ------------------------------------------------------------------ Value

int64_t Value::as_int() const
{
    switch (kind)
    {
    case Kind::Int:  return i;
    case Kind::Real: return (int64_t)r;
    case Kind::Text:
    {
        if (s.empty()) return 0;
        char* end = nullptr;
        long long v = std::strtoll(s.c_str(), &end, 10);
        return (end && end != s.c_str()) ? (int64_t)v : 0;
    }
    default: return 0;
    }
}

double Value::as_double() const
{
    switch (kind)
    {
    case Kind::Int:  return (double)i;
    case Kind::Real: return r;
    case Kind::Text:
    {
        if (s.empty()) return 0.0;
        char* end = nullptr;
        double v = std::strtod(s.c_str(), &end);
        return (end && end != s.c_str()) ? v : 0.0;
    }
    default: return 0.0;
    }
}

std::string Value::as_text() const
{
    switch (kind)
    {
    case Kind::Text:
    case Kind::Blob: return s;
    case Kind::Int:  return format("%lld", (long long)i);
    case Kind::Real: return format("%.6g", r);
    default:         return std::string();
    }
}

int64_t Value::as_time_sec() const
{
    int64_t t = as_int();
    if (t > 1000000000000LL) t /= 1000;   // 毫秒 -> 秒
    return t;
}

// ------------------------------------------------------------------ Schema

int TableSchema::column_index(const std::string& col) const
{
    for (size_t i = 0; i < columns.size(); ++i)
        if (columns[i].name == col) return (int)i;
    return -1;
}

// ------------------------------------------------------------------ 建表 SQL 解析
//
// 只为了拿到列顺序。写法很多（带引号、带约束、带 WITHOUT ROWID），
// 所以按"最外层括号"切，再按顶层逗号拆字段。

static void parse_columns(const std::string& sql, std::vector<Column>& out)
{
    size_t lp = sql.find('(');
    if (lp == std::string::npos) return;

    int depth = 0;
    size_t end = std::string::npos;
    for (size_t i = lp; i < sql.size(); ++i)
    {
        if (sql[i] == '(') depth++;
        else if (sql[i] == ')') { depth--; if (depth == 0) { end = i; break; } }
    }
    if (end == std::string::npos) return;

    std::string body = sql.substr(lp + 1, end - lp - 1);

    std::vector<std::string> parts;
    std::string cur;
    depth = 0;
    bool in_str = false;
    for (size_t i = 0; i < body.size(); ++i)
    {
        char c = body[i];
        if (in_str)
        {
            cur.push_back(c);
            if (c == '\'') in_str = false;
            continue;
        }
        if (c == '\'') { in_str = true; cur.push_back(c); continue; }
        if (c == '(') depth++;
        if (c == ')') depth--;
        if (c == ',' && depth == 0) { parts.push_back(cur); cur.clear(); continue; }
        cur.push_back(c);
    }
    if (!trim(cur).empty()) parts.push_back(cur);

    static const char* kKeywords[] = {
        "CONSTRAINT", "PRIMARY", "UNIQUE", "CHECK", "FOREIGN", "NOT", "NULL", "DEFAULT",
        nullptr
    };

    for (const std::string& raw : parts)
    {
        std::string seg = trim(raw);
        if (seg.empty()) continue;

        // 跳过表级约束行
        bool is_constraint = false;
        for (int i = 0; kKeywords[i]; ++i)
            if (upper(seg).rfind(kKeywords[i], 0) == 0) { is_constraint = true; break; }
        if (is_constraint) continue;

        // 首段是列名，可能是 "name" [type]
        std::string name;
        size_t p = 0;
        if (seg[0] == '"' || seg[0] == '[' || seg[0] == '`')
        {
            char q = seg[0] == '[' ? ']' : seg[0];
            size_t qe = seg.find(q, 1);
            if (qe == std::string::npos) continue;
            name = seg.substr(1, qe - 1);
            p = qe + 1;
        }
        else
        {
            size_t sp = seg.find_first_of(" \t");
            name = (sp == std::string::npos) ? seg : seg.substr(0, sp);
            p = (sp == std::string::npos) ? seg.size() : sp;
        }
        if (name.empty()) continue;

        Column c;
        c.name = name;

        std::string rest = trim(seg.substr(std::min(p, seg.size())));
        if (!rest.empty())
        {
            size_t sp2 = rest.find_first_of(" \t");
            c.type = (sp2 == std::string::npos) ? rest : rest.substr(0, sp2);
        }
        out.push_back(c);
    }
}

// ------------------------------------------------------------------ Database

const uint8_t* Database::page_at(int page_no) const
{
    if (page_no <= 0 || page_size_ <= 0) return nullptr;
    size_t off = (size_t)(page_no - 1) * (size_t)page_size_;
    if (off + (size_t)page_size_ > data_.size()) return nullptr;
    return data_.data() + off;
}

const uint8_t* Database::btree_at(int page_no, size_t& span, const uint8_t** base_out) const
{
    const uint8_t* p = page_at(page_no);
    if (!p) { span = 0; if (base_out) *base_out = nullptr; return nullptr; }
    if (base_out) *base_out = p;

    if (page_no == 1)
    {
        // 页 1 的前 100 字节是文件头；B-tree 头在 100，可用空间也少 100。
        span = (size_t)page_size_ - 100;
        return p + 100;
    }
    span = (size_t)page_size_;
    return p;
}

bool Database::parse_header()
{    if (data_.size() < 100) { err_ = "文件太短，不是 SQLite 库"; return false; }
    if (std::memcmp(data_.data(), "SQLite format 3\0", 16) != 0)
    {
        err_ = "文件头魔数不匹配（不是 SQLite 库）";
        return false;
    }

    uint32_t ps = rd_be16(data_.data() + 16);
    if (ps == 1) ps = 65536;
    if (ps < 512 || ps > 65536 || (ps & (ps - 1)) != 0)
    {
        err_ = format("页大小非法：%u", (unsigned)ps);
        return false;
    }

    page_size_ = (int)ps;
    usable_    = page_size_ - (int)data_[20];
    if (usable_ < 480) { err_ = "可用页空间过小"; return false; }

    uint32_t pc = rd_be32(data_.data() + 28);
    page_count_ = (int)pc;
    if (page_count_ <= 0 || (size_t)page_count_ * (size_t)page_size_ > data_.size())
        page_count_ = (int)(data_.size() / (size_t)page_size_);
    if (page_count_ <= 0) { err_ = "页数为 0"; return false; }

    uint32_t enc = rd_be32(data_.data() + 56);
    utf8_ = (enc == 0 || enc == 1);     // 0 是"未设置"，按 UTF-8 处理
    return true;
}

bool Database::parse_master()
{
    // sqlite_master 的 root 固定是第 1 页
    size_t span = 0;
    const uint8_t* base = nullptr;
    const uint8_t* p = btree_at(1, span, &base);
    if (!p) { err_ = "读不到 sqlite_master 页"; return false; }
    if (p[0] != 13) { err_ = format("sqlite_master 不是表叶页（type=%d）", (int)p[0]); return false; }

    std::vector<Row> rows;
    walk(1, rows, 0, &err_);
    master_rows_ = (int)rows.size();
    if (rows.empty() && !err_.empty()) return false;

    // 诊断：把每行的列数与第 0/1 列打出来（自检用）
    for (size_t i = 0; i < rows.size() && i < 8; ++i)
    {
        const Row& r = rows[i];
        master_diag_ += format("[%zu n=%zu t=%s name=%s]", i, r.size(),
                               r.empty() ? "?" : r[0].as_text().c_str(),
                               r.size() < 2 ? "?" : r[1].as_text().c_str());
    }

    for (const Row& r : rows)
    {
        // type, name, tbl_name, rootpage, sql
        if (r.size() < 5) continue;
        if (r[0].as_text() != "table") continue;

        TableSchema t;
        t.name      = r[1].as_text();
        t.root_page = (int)r[3].as_int();
        t.sql       = r[4].as_text();
        if (t.name.empty() || t.root_page <= 0) continue;
        parse_columns(t.sql, t.columns);
        tables_.push_back(t);
    }
    return true;
}

// 递归遍历表 B-tree
void Database::walk(int page_no, std::vector<Row>& out, int depth, std::string* err) const
{
    if (depth > 32) { if (err) *err = "B-tree 递归过深（文件可能损坏）"; return; }

    size_t span = 0;
    const uint8_t* base = nullptr;
    const uint8_t* p = btree_at(page_no, span, &base);
    if (!p) { if (err) *err = format("页 %d 越界", page_no); return; }

    // 页 1 少了 100 字节文件头；cell 偏移相对 base，边界相对整页。
    const size_t hdr_off = (page_no == 1) ? 100 : 0;
    const size_t usable = (size_t)usable_ - hdr_off;
    const size_t page_sz = (size_t)page_size_;

    uint8_t type = p[0];
    uint32_t ncell = rd_be16(p + 3);

    // ★ cell 指针数组紧跟在页头后面：表叶页头 8 字节（type/freeblock/ncell/
    //   content/frag），内部页头 12 字节 —— 多出来的 4 字节是「最右子页号」。
    //   这里曾经两种页都按 8 算，于是内部页把右子页号当成第 0 个 cell 偏移，
    //   读出一个天文数字的页号（实测 1986491489），整表只扫到两行就报「页越界」。
    //   IPC_MEMORY_CACHE__prod 一旦从单页长成多层 B-tree 就必然踩到。
    const uint32_t ptr_base = (type == 5) ? 12u : 8u;

    if (type == 5)   // interior table
    {
        uint32_t right = rd_be32(p + 8);
        for (uint32_t i = 0; i < ncell; ++i)
        {
            uint32_t cptr = ptr_base + i * 2;
            if ((size_t)cptr + 2 > span) break;
            uint32_t off = rd_be16(p + cptr);
            if (off < hdr_off || (size_t)off + 4 > page_sz) continue;
            walk((int)rd_be32(base + off), out, depth + 1, err);
        }
        walk((int)right, out, depth + 1, err);
        return;
    }

    if (type != 13) return;   // 索引页 / 坏页一律跳过

    for (uint32_t i = 0; i < ncell; ++i)
    {
        uint32_t cptr = ptr_base + i * 2;
        if ((size_t)cptr + 2 > span) break;
        uint32_t off = rd_be16(p + cptr);
        if (off < hdr_off || (size_t)off >= page_sz) continue;

        const uint8_t* cell = base + off;
        size_t avail = page_sz - off;
        size_t used = 0;
        uint64_t plen = rd_varint(cell, avail, used);
        if (used == 0) continue;
        size_t hdr = used;

        size_t ur = 0;
        if (hdr >= avail) continue;
        rd_varint(cell + hdr, avail - hdr, ur);   // rowid，读出去丢掉
        if (ur == 0) continue;
        hdr += ur;

        Row row = decode_cell_payload(plen, cell + hdr, avail - hdr, usable);
        if (!row.empty()) out.push_back(row);
    }
}

Row Database::decode_cell_payload(uint64_t plen, const uint8_t* local, size_t avail, size_t usable) const
{
    size_t x = usable - 35;

    if (plen <= (uint64_t)x)
    {
        if (plen > avail) return Row();
        return decode_record(local, (size_t)plen);
    }

    // 溢出：本地存 M + 余数，剩下沿链走
    size_t m = (usable - 12) * 32 / 255 - 23;
    size_t local_len = m + (size_t)((plen - m) % (usable - 4));
    if (local_len + 4 > avail) local_len = avail >= 4 ? avail - 4 : 0;

    std::vector<uint8_t> buf;
    buf.reserve((size_t)plen);
    buf.insert(buf.end(), local, local + local_len);

    if (local_len + 4 > avail) return Row();
    uint32_t next = rd_be32(local + local_len);

    // 溢出链上的页永远不会是第 1 页，直接用页整幅
    const size_t over_usable = (size_t)usable_;

    size_t remain = (size_t)plen - local_len;
    std::set<uint32_t> seen;
    while (next && remain > 0 && seen.insert(next).second)
    {
        const uint8_t* op = page_at((int)next);
        if (!op) break;
        // ★ 溢出页的**前 4 字节**是下一页号，数据从偏移 4 开始，容量 usable-4。
        //   这里曾经把布局反了（数据从 0 开始、页号读在页尾），于是只要 cell
        //   真的溢出（>4KB 的 data 列）就整行丢弃 —— 本场玩家那条 27KB 的记录
        //   正是这样被吃掉的，界面表现就是「读不到实时对局名单」。
        size_t take = remain < over_usable - 4 ? remain : over_usable - 4;
        buf.insert(buf.end(), op + 4, op + 4 + take);
        remain -= take;
        next = rd_be32(op);
    }
    if (remain > 0) return Row();

    return decode_record(buf.data(), buf.size());
}

Row Database::decode_record(const uint8_t* p, size_t n) const
{
    Row row;
    if (!p || n == 0) return row;

    size_t used = 0;
    uint64_t hlen = rd_varint(p, n, used);
    if (used == 0 || hlen == 0 || hlen > n) return row;

    // 先读 serial type 列表
    std::vector<uint64_t> types;
    size_t pos = used;
    while (pos < (size_t)hlen)
    {
        size_t u = 0;
        uint64_t st = rd_varint(p + pos, (size_t)hlen - pos, u);
        if (u == 0) return row;
        types.push_back(st);
        pos += u;
    }

    size_t body = (size_t)hlen;
    for (uint64_t st : types)
    {
        Value v;
        size_t len = 0;

        if (st == 0)       { v.kind = Value::Kind::Null; len = 0; }
        else if (st <= 4)  { v.kind = Value::Kind::Int; len = (size_t)st; }
        else if (st == 5)  { v.kind = Value::Kind::Int; len = 6; }
        else if (st == 6)  { v.kind = Value::Kind::Int; len = 8; }
        else if (st == 7)  { v.kind = Value::Kind::Real; len = 8; }
        else if (st == 8)  { v.kind = Value::Kind::Int; v.i = 0; len = 0; }
        else if (st == 9)  { v.kind = Value::Kind::Int; v.i = 1; len = 0; }
        else if (st == 10 || st == 11) { v.kind = Value::Kind::Null; len = 0; }
        else if ((st & 1) == 0) { v.kind = Value::Kind::Blob; len = (size_t)((st - 12) / 2); }
        else                    { v.kind = Value::Kind::Text; len = (size_t)((st - 13) / 2); }

        if (body + len > n) { v.kind = Value::Kind::Null; v.s.clear(); row.push_back(v); break; }

        switch (v.kind)
        {
        case Value::Kind::Int:  v.i = rd_be_signed(p + body, (int)len); break;
        case Value::Kind::Real: v.r = rd_be_f64(p + body); break;
        case Value::Kind::Text:
        case Value::Kind::Blob: v.s.assign((const char*)(p + body), len); break;
        default: break;
        }
        body += len;
        row.push_back(v);
    }
    return row;
}

const TableSchema* Database::table(const std::string& name) const
{
    for (const TableSchema& t : tables_)
        if (t.name == name) return &t;
    return nullptr;
}

bool Database::scan(const std::string& table_name,
                    const std::function<bool(const Row&)>& cb,
                    std::string* err,
                    int page_limit) const
{
    const TableSchema* t = table(table_name);
    if (!t) { if (err) *err = format("表不存在：%s", table_name.c_str()); return false; }

    std::vector<Row> rows;
    std::string local;
    walk(t->root_page, rows, 0, &local);
    if (page_limit > 0 && (int)rows.size() > page_limit)
        rows.resize((size_t)page_limit);

    for (const Row& r : rows)
        if (!cb(r)) break;

    if (err) *err = local;
    return true;
}

bool Database::latest_text_row(const std::string& table_name,
                               const std::string& filter_col, const std::string& filter_val,
                               const std::string& order_col,
                               Row& out) const
{
    const TableSchema* t = table(table_name);
    if (!t) return false;

    int ic = t->column_index(filter_col);
    int io = t->column_index(order_col);
    if (ic < 0 || io < 0) return false;

    int64_t best = 0;
    bool found = false;
    scan(table_name, [&](const Row& r) -> bool {
        if ((size_t)ic >= r.size() || (size_t)io >= r.size()) return true;
        if (r[ic].as_text() != filter_val) return true;
        int64_t v = r[io].as_time_sec();
        if (!found || v > best) { best = v; out = r; found = true; }
        return true;
    }, nullptr);
    return found;
}

// ------------------------------------------------------------------ WAL 叠加

static void apply_wal(const std::wstring& db_path, std::vector<uint8_t>& data, int page_size)
{
    auto wal_bytes = read_file(db_path + L"-wal");
    if (!wal_bytes || wal_bytes->size() < 32 + 24) return;

    const std::vector<uint8_t>& w = *wal_bytes;
    uint32_t magic = rd_be32(w.data());
    if (magic != 0x377f0682u && magic != 0x377f0683u) return;

    uint32_t wps = rd_be32(w.data() + 8);
    if (wps == 1) wps = 65536;
    if (wps != (uint32_t)page_size) return;      // 页大小不一致就别猜了

    uint32_t salt1 = rd_be32(w.data() + 16);
    uint32_t salt2 = rd_be32(w.data() + 20);

    const size_t frame_sz = 24 + (size_t)wps;
    size_t nframes = (w.size() - 32) / frame_sz;
    if (nframes == 0) return;

    // 只认最后一个「提交帧」（帧头 [4] 非 0）为止的内容
    size_t last_commit = (size_t)-1;
    for (size_t i = 0; i < nframes; ++i)
    {
        const uint8_t* f = w.data() + 32 + i * frame_sz;
        if (rd_be32(f + 8) != salt1 || rd_be32(f + 12) != salt2) break;
        if (rd_be32(f + 4) != 0) last_commit = i;
    }
    if (last_commit == (size_t)-1) return;

    for (size_t i = 0; i <= last_commit; ++i)
    {
        const uint8_t* f = w.data() + 32 + i * frame_sz;
        uint32_t pno = rd_be32(f);
        if (pno == 0) continue;
        size_t off = (size_t)(pno - 1) * (size_t)wps;
        if (off + wps > data.size()) data.resize(off + wps, 0);
        std::memcpy(data.data() + off, f + 24, wps);
    }
}

// ------------------------------------------------------------------ 打开

bool Database::open(const std::wstring& path, std::string* err)
{
    auto bytes = read_file(path);
    if (!bytes || bytes->empty())
    {
        err_ = "IPC.db 读不出来";
        if (err) *err = err_;
        return false;
    }

    data_ = *bytes;

    // 头解析必须在叠 WAL 之前（WAL 只覆盖页，不动头），但页大小要从头里拿
    if (data_.size() >= 100 && std::memcmp(data_.data(), "SQLite format 3\0", 16) == 0)
    {
        uint32_t ps = rd_be16(data_.data() + 16);
        if (ps == 1) ps = 65536;
        if (ps >= 512) apply_wal(path, data_, (int)ps);
    }

    return load_bytes(data_, err);
}

bool Database::load_bytes(const std::vector<uint8_t>& bytes, std::string* err)
{
    data_ = bytes;
    err_.clear();
    ok_   = false;
    tables_.clear();
    page_size_ = page_count_ = usable_ = 0;

    if (!parse_header()) { if (err) *err = err_; return false; }
    if (!parse_master()) { if (err) *err = err_; return false; }

    ok_ = true;
    return true;
}

// ------------------------------------------------------------------ 信封拆分

bool split_envelope(const std::string& text, std::string& prefix, std::string& b64)
{
    size_t sp = text.find("$$");
    if (sp == std::string::npos) return false;

    std::string head = text.substr(0, sp);
    if (head.size() != 6) return false;
    for (char c : head)
        if (c < '0' || c > '9') return false;

    prefix = head;
    b64    = text.substr(sp + 2);
    return !b64.empty();
}

// ------------------------------------------------------------------ IPC 库

bool open_ipc_db(const std::string& steamid, Database& db, std::string* err)
{
    std::wstring path = ipc_db_copy_dir(steamid);
    if (path.empty())
    {
        if (err) *err = "IPC.db 不存在或复制失败";
        return false;
    }
    return db.open(path, err);
}

// ------------------------------------------------------------------ 自检

std::string Database::debug_info() const
{
    size_t span = 0;
    const uint8_t* p = btree_at(1, span, nullptr);
    if (!p) return "页 1 读不到";
    return format("页1 span=%zu type=%d ncell=%u freeblock=%u usable=%d master行=%d 表=%zu %s",
                  span, (int)p[0], (unsigned)rd_be16(p + 3), (unsigned)rd_be16(p + 5),
                  usable_, master_rows_, tables_.size(), master_diag_.c_str());
}

bool sqlite_selfcheck(std::string& detail)
{
    std::string err;

    // 构造一个内存里的最小 SQLite 库不现实（要自己写 B-tree），
    // 所以这里只验能离线验的部分 + 真机文件（有就验）。
    struct Case { std::string text; bool ok; const char* head; const char* tail; };
    const Case cases[] = {
        { "123456$$AAAA", true,  "123456", "AAAA" },
        { "000000$$x",    true,  "000000", "x"    },
        { "12345$$AAAA",  false, "",       ""     },
        { "1234567$$A",   false, "",       ""     },
        { "abcdef$$AAAA", false, "",       ""     },
        { "123456AAAA",   false, "",       ""     },
        { "123456$$",     false, "",       ""     },
    };

    int pass = 0, fail = 0;
    std::string bad;
    for (const Case& c : cases)
    {
        std::string p, b;
        bool got = split_envelope(c.text, p, b);
        bool good = (got == c.ok) && (!got || (p == c.head && b == c.tail));
        if (good) pass++;
        else { fail++; if (bad.empty()) bad = c.text; }
    }

    // 真机 IPC 库（存在才验）
    std::string live = "未找到 IPC.db（跳过）";
    std::string sid  = detect_active_account();
    if (!sid.empty())
    {
        Database db;
        std::string e;
        if (!open_ipc_db(sid, db, &e))
        {
            live = "打开失败：" + e;
        }
        else
        {
            int ntab = (int)db.tables().size();
            int nrow = 0;
            int norg = 0;
            db.scan("IPC_MEMORY_CACHE__prod", [&](const Row&) -> bool { nrow++; return true; }, nullptr, 200000);
            const TableSchema* t = db.table("IPC_MEMORY_CACHE__prod");
            if (t)
            {
                int io = t->column_index("org");
                if (io >= 0)
                    db.scan("IPC_MEMORY_CACHE__prod", [&](const Row& r) -> bool {
                        if ((size_t)io < r.size() && r[io].as_text() == "COMMON_GET_QUERY_MATCH_PLAYER_REQ") norg++;
                        return true;
                    }, nullptr, 200000);
            }
            live = format("页大小 %d · 页数 %d · 表 %d 张 · 缓存行 %d 行 · 本场玩家记录 %d 行",
                          db.page_size(), db.page_count(), ntab, nrow, norg);
            if (ntab <= 0) fail++;
            else pass++;
        }
    }

    std::string note;
    if (fail && !bad.empty()) note = format("（首例 %s）", bad.c_str());

    detail = format("信封拆分 %d/%d 通过%s；IPC.db：%s",
                    pass, pass + fail, note.c_str(), live.c_str());
    return fail == 0;
}

} // namespace sqlite
} // namespace csbox
