// CS Box C++ 版 · SQLite 只读读取器
//
// 完美客户端的 IPC 内存缓存落在 %APPDATA%\Wmpvp\db\<steamid>.IPC.db，那是个
// 标准 SQLite 库。这一层不引入 sqlite3 依赖（用户要求零第三方库），自己解析
// 文件格式，只实现"读"这一半：
//
//   · 100 字节文件头（页大小、UTF-8 编码标志）
//   · sqlite_master（root page 1）里两张表：table / index
//   · 表 B-tree 遍历（interior 5 递归 + leaf 13）
//   · cell payload 的溢出页链（大 value 会溢出到后续页）
//   · record 解码（varint 头 + serial type + body）
//
// 不实现的（用不到，写出来只会是负担）：
//   · 任何写操作、回滚日志、freelist 复用
//   · 索引 B-tree 查询（全表扫描的量级是几十行）
//   · WITHOUT ROWID 表、虚拟表、触发器
//   · 页级缓存（一次性把文件读进内存，8 MB 量级）
//
// ★ WAL：客户端开着 WAL，最新行只在 -wal 文件里。调用方必须先把
//   db / -wal / -shm 三件套复制出来再打开（见 wmcred.h 的 read_ipc_db），
//   或者直接用 load_wal_aware() 让它自己拼。

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace csbox {
namespace sqlite {

// ------------------------------------------------------------------ 值

struct Value
{
    enum class Kind { Null, Int, Real, Text, Blob };

    Kind        kind = Kind::Null;
    int64_t     i    = 0;
    double      r    = 0.0;
    std::string s;              // Text 是 UTF-8；Blob 是原字节

    bool        is_null() const { return kind == Kind::Null; }
    bool        is_text() const { return kind == Kind::Text; }
    bool        is_blob() const { return kind == Kind::Blob; }

    int64_t     as_int() const;
    double      as_double() const;
    std::string as_text() const;

    // Blob 按字节原样返回，不猜编码
    std::string as_bytes() const { return s; }

    // 时间戳统一成**秒**：客户端两种精度混着写，>1e12 当毫秒除 1000。
    int64_t     as_time_sec() const;
};

using Row = std::vector<Value>;

// ------------------------------------------------------------------ 表结构

struct Column
{
    std::string name;
    std::string type;       // 原文，如 "TEXT"
};

struct TableSchema
{
    std::string          name;
    std::string          sql;       // sqlite_master.sql 原文
    std::vector<Column>  columns;
    int                  root_page = 0;

    // 找不到返回 -1
    int column_index(const std::string& col) const;
};

// ------------------------------------------------------------------ 库

class Database
{
public:
    // 打开一个可能带 WAL 的库：依次尝试 <path> / <path>-wal / <path>-shm，
    // 把 WAL 里的帧叠到主库页上再解析。
    bool open(const std::wstring& path, std::string* err = nullptr);

    // 直接从内存字节解析（调用方自己负责把三件套拼好）
    bool load_bytes(const std::vector<uint8_t>& bytes, std::string* err = nullptr);

    bool ok() const { return ok_; }
    int  page_size() const { return page_size_; }
    int  page_count() const { return page_count_; }

    const std::vector<TableSchema>& tables() const { return tables_; }
    const TableSchema* table(const std::string& name) const;

    // 全表扫描。cb 返回 false 提前停止。
    // page_limit 是防呆上限（坏文件里可能成环），0 = 不限制。
    bool scan(const std::string& table,
              const std::function<bool(const Row&)>& cb,
              std::string* err = nullptr,
              int page_limit = 20000) const;

    // 按某列等于某个文本值过滤，取另一列（通常是 update_time）最大的一行。
    // 找不到返回 false，不设 err。
    bool latest_text_row(const std::string& table,
                         const std::string& filter_col, const std::string& filter_val,
                         const std::string& order_col,
                         Row& out) const;

    const std::string& error() const { return err_; }

    // 解析诊断（自检用）：页 1 头 + sqlite_master 行数
    std::string debug_info() const;

private:
    bool  parse_header();
    bool  parse_master();
    void  walk(int page_no, std::vector<Row>& out, int depth, std::string* err) const;
    Row   decode_cell_payload(uint64_t payload_len, const uint8_t* p, size_t avail, size_t usable) const;
    Row   decode_record(const uint8_t* p, size_t n) const;
    const uint8_t* page_at(int page_no) const;

    // ★ 第 1 页特殊：文件头占掉前 100 字节，B-tree 头从 100 开始；但 cell
    //   偏移（cell pointer array 里的值）是**相对页起始**算的，对页 1 就是
    //   data_ + 0。所以 base_out 回填页基址（cell 用），返回值是 B-tree 头
    //   指针（头字段用），span 回填从 B-tree 头到页尾的字节数。
    const uint8_t* btree_at(int page_no, size_t& span, const uint8_t** base_out) const;

    std::string         err_;
    bool                ok_ = false;
    std::vector<uint8_t> data_;
    int                 page_size_  = 0;
    int                 page_count_ = 0;
    int                 usable_     = 0;    // page_size - reserved
    bool                utf8_       = true;
    int                 master_rows_ = 0;
    std::string         master_diag_;
    std::vector<TableSchema> tables_;
};

// ------------------------------------------------------------------ 工具

// 把 "<6位数字>$$<base64>" 拆开。不是这个形状返回 false。
bool split_envelope(const std::string& text, std::string& prefix, std::string& b64);

// 直接打开完美客户端的 IPC 库：内部先调 wmcred 的 ipc_db_copy_dir() 把
// db / -wal / -shm 三件套复制到临时目录（客户端独占原文件，不复制读不到
// WAL 里的最新行），再从副本解析。失败返回 false。
bool open_ipc_db(const std::string& steamid, Database& db, std::string* err = nullptr);

bool sqlite_selfcheck(std::string& detail);

} // namespace sqlite
} // namespace csbox
