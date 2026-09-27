// UI rendering. All geometry is in logical pixels; paint applies DPI once.
#include "app.h"
#include "base.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace csbox { namespace ui {
namespace {
std::wstring W(const std::string& value) { return u8_to_w(value); }
gd::Rect rect(const RECT& value)
{
    return gd::Rect((int)value.left,(int)value.top,(int)(value.right-value.left),(int)(value.bottom-value.top));
}
Align alignment(int value) { return value==1?A_CENTER:value==2?A_RIGHT:A_LEFT; }
// Shared column edges for headers and rows. Ellipsis keeps text inside each cell.
RECT cell(const RECT& area,const Col* columns,int index,int total,int top,int height)
{
    int offset=0;
    for(int i=0;i<index;++i) offset+=columns[i].w;
    const int width=area.right-area.left;
    const int left=area.left+MulDiv(offset,width,total);
    const int right=area.left+MulDiv(offset+columns[index].w,width,total);
    return {left+2,top,right-2,top+height};
}
std::wstring number(const Json& value,int digits)
{
    if(value.is_null()) return L"—";
    const double n=value.as_double();
    if(!std::isfinite(n)) return L"—";
    char buffer[64]; std::snprintf(buffer,sizeof(buffer),"%.*f",digits,n);
    return W(buffer);
}
std::wstring date_text(const std::string& value)
{
    if(value.size()>=16 && value[4]=='-' && value[7]=='-') return W(value.substr(5,11));
    return value.empty()?L"—":W(value);
}
}
void App::button(gd::Graphics& g,const Region& control,const std::wstring& label,bool on)
{
    const bool available=enabled(control.hit,control.arg);
    const bool hot=available && hot_==control.hit && hot_arg_==control.arg;
    const bool pressed=hot && pressed_==control.hit && pressed_arg_==control.arg;
    const Rgb bg=on?pal_.ACCENT:pressed?pal_.TREE_SEL:hot?pal_.BTN_HOVER:pal_.BTN_BG;
    const Rgb fg=!available?pal_.DIM:on?pal_.BG:pal_.BTN_FG;
    fill_round(g,control.rc,6,bg);
    stroke_round(g,control.rc,6,on?pal_.ACCENT:pal_.BTN_EDGE);
    text(g,label,control.rc,fg,12,false,A_CENTER);
    if(available && focus_==control.hit && focus_arg_==control.arg && GetFocus()==hwnd_)
    {
        RECT focus=control.rc; InflateRect(&focus,-3,-3);
        stroke_round(g,focus,4,pal_.ACCENT);
    }
}
void App::draw_top(gd::Graphics& g)
{
    const Region* license=region(Hit::PanelSettings,0);
    const int title_room=license ? (int)license->rc.left-PADX-12 : 170;
    text(g,L"CS Box",RECT{PADX,12,PADX+std::min(100,title_room),56},pal_.TEXT,22,true);
    if(title_room>=170)
        text(g,std::wstring(L"V")+VERSION,RECT{PADX+106,12,PADX+170,56},pal_.ACCENT,12);
    if(license)
    {
        text(g,lic_line(),license->rc,activated_?pal_.WIN:pal_.GOLD,12,false,A_RIGHT);
        if(focus_==Hit::PanelSettings && GetFocus()==hwnd_)
            stroke_round(g,license->rc,4,pal_.ACCENT);
        const int left=PADX+178,right=license->rc.left-12;
        if(right-left>72)
        {
            const bool busy=busy_.load();
            const std::wstring status=busy?L"正在刷新…":fails_>=3?L"连续失败":L"就绪";
            text(g,status,RECT{left,12,right,56},busy?pal_.GOLD:fails_>=3?pal_.LOSE:pal_.DIM,12);
        }
    }
    for(const Region& control:regs_)
        if(control.hit==Hit::BtnRefresh || control.hit==Hit::BtnElevate ||
           control.hit==Hit::BtnLogs || control.hit==Hit::BtnSettings)
            button(g,control,control.label,false);
}
void App::draw_team(gd::Graphics& g,const RECT& area,const std::vector<TRow>& rows,
    const std::wstring& title,Rgb accent,bool mask,int side)
{
    GraphicsStateGuard state(g);
    g.SetClip(rect(area),gd::CombineModeIntersect);
    fill_round(g,area,8,panel_at(area,pal_.PANEL));
    stroke_round(g,area,8,pal_.BORDER);
    text(g,title,RECT{area.left+12,area.top,area.right-145,area.top+BAR},accent,13,true);
    if(mask) text(g,L"未激活 · 数据已隐藏",RECT{area.right-150,area.top,area.right-10,area.top+BAR},pal_.GOLD,11,false,A_RIGHT);
    int y=area.top+BAR;
    for(int c=0;c<TEAM_N;++c)
        text(g,TEAM_COLS[c].head,cell(area,TEAM_COLS,c,TEAM_W,y,HDR),pal_.DIM,11,false,alignment(TEAM_COLS[c].align));
    hline(g,area.left,area.right,y+HDR-1,pal_.BORDER);
    y+=HDR;
    for(int i=0;i<TEAM_ROWS;++i,y+=RH)
    {
        RECT line{area.left+1,y,area.right-1,y+RH};
        const bool active=sel_side_==side && sel_row_==i;
        const bool hot=hot_==Hit::TeamRow && hot_arg_==side*100+i;
        if(active) fill_rect(g,line,pal_.TREE_SEL);
        else if(hot) fill_rect(g,line,pal_.BTN_HOVER);
        else if(i%2) fill_rect(g,line,pal_.PANEL_ALT);
        if(i<(int)rows.size())
        {
            const TRow& row=rows[i];
            for(int c=0;c<TEAM_N;++c)
            {
                const bool hidden=mask && c>=2;
                const std::wstring value=hidden?L"•••":row.cells[c].empty()?L"—":row.cells[c];
                Rgb color=hidden?pal_.DIM:pal_.TEXT;
                if(c==1) color=row.ban_pac?pal_.LOSE:row.ban_ok?pal_.GOLD:pal_.DIM;
                if(!hidden && (c==2 || c==3)) color=theme::rank_color(w_to_u8(row.cells[c]),prefs_.theme);
                text(g,value,cell(area,TEAM_COLS,c,TEAM_W,y,RH),color,12,c==0,
                    alignment(TEAM_COLS[c].align),true,TEAM_COLS[c].mono);
            }
            if(focus_==Hit::TeamRow && focus_arg_==side*100+i && GetFocus()==hwnd_)
                stroke_round(g,line,2,pal_.ACCENT);
        }
    }
    if(rows.empty()) text(g,L"等待对局名单",RECT{area.left,y-3*RH,area.right,y-2*RH},pal_.DIM,12,false,A_CENTER);
    y+=6;
    const int slots=std::max(0,(int)(area.bottom-y)/(BANLH+4));
    const int count=(int)std::count_if(rows.begin(),rows.end(),[](const TRow& r) {return r.ban_ok && !r.ban.empty();});
    int shown=0;
    for(const TRow& row:rows)
    {
        if(!row.ban_ok || row.ban.empty()) continue;
        if(shown>=slots) break;
        RECT banner{area.left+5,y,area.right-5,y+BANLH};
        fill_round(g,banner,4,row.ban_pac?pal_.BAN_BG:pal_.BAN_BG_WARN);
        RECT label=banner; InflateRect(&label,-6,0);
        const std::wstring message=shown==slots-1 && count>slots
            ? L"另有 "+std::to_wstring(count-shown)+L" 条封禁信息 · 选择玩家查看"
            : row.cells[0]+L"："+row.ban;
        text(g,message,label,row.ban_pac?pal_.LOSE:pal_.GOLD,11);
        y+=BANLH+4;
        if(++shown==TEAM_ROWS) break;
    }
}
void App::draw_teams(gd::Graphics& g)
{
    draw_team(g,lay_.mine,snap_.mine,L"己方",pal_.WIN,false,0);
    draw_team(g,lay_.foes,snap_.foes,L"对方",pal_.LOSE,!activated_,1);
}
void App::draw_detail(gd::Graphics& g)
{
    const TRow* row=selected_row();
    const bool masked=sel_side_==1 && !activated_;
    fill_round(g,lay_.dtitle,6,panel_at(lay_.dtitle,pal_.PANEL));
    std::wstring title=L"对局明细 · 选择上方玩家";
    if(row) title=row->cells[0]+(masked?L" · 战绩已隐藏":L" · 最近 "+std::to_wstring(row->recent.size())+L" 场");
    if(row && !row->ban.empty()) title+=L" · "+row->ban;
    RECT title_box=lay_.dtitle; title_box.left+=12; title_box.right-=124;
    text(g,title,title_box,row?pal_.ACCENT:pal_.DIM,13,true);
    for(Hit hit:{Hit::DetailUp,Hit::DetailDown})
        if(const Region* control=region(hit,0)) button(g,*control,control->label,false);
    for(int c=0;c<DET_N;++c)
        text(g,DET_COLS[c].head,cell(lay_.dhead,DET_COLS,c,DET_W,lay_.dhead.top,HDR),pal_.DIM,11,false,alignment(DET_COLS[c].align));
    hline(g,lay_.dhead.left,lay_.dhead.right,lay_.dhead.bottom-1,pal_.BORDER);
    GraphicsStateGuard state(g);
    g.SetClip(rect(lay_.detail),gd::CombineModeIntersect);
    if(masked && row)
    {
        text(g,L"激活后可查看对方战绩",lay_.detail,pal_.GOLD,13,false,A_CENTER);
        return;
    }
    if(!row || row->recent.empty())
    {
        text(g,row?L"暂无近期比赛记录":L"选中玩家后，可在这里查看比赛记录",lay_.detail,pal_.DIM,13,false,A_CENTER);
        return;
    }
    int y=lay_.detail.top;
    for(int i=detail_offset_;i<(int)row->recent.size() && i<detail_offset_+lay_.det_rows;++i,y+=RH)
    {
        const Json& match=row->recent[i];
        RECT line{lay_.detail.left,y,lay_.detail.right,y+RH};
        if(i%2) fill_rect(g,line,pal_.PANEL_ALT);
        const bool has_result=!match["is_win"].is_null();
        const bool win=match["is_win"].as_bool();
        std::wstring values[8];
        values[0]=date_text(match["date"].as_str()); values[1]=W(match["map"].as_str());
        values[2]=has_result?(win?L"胜":L"负"):L"—";
        values[3]=number(match["rating"],2); values[4]=number(match["rws"],2);
        values[5]=number(match["adr"],1); values[6]=L"—";
        const double death=match["death"].as_double();
        if(death>0 && !match["kill"].is_null())
            values[6]=number(Json(match["kill"].as_double()/death),2);
        values[7]=number(match["level_info"]["level_elo"],0);
        for(int c=0;c<DET_N;++c)
        {
            const Rgb color=c==2 && has_result?(win?pal_.WIN:pal_.LOSE):pal_.TEXT;
            text(g,values[c],cell(lay_.detail,DET_COLS,c,DET_W,y,RH),color,12,false,
                alignment(DET_COLS[c].align),true,DET_COLS[c].mono);
        }
    }
    if((int)row->recent.size()>lay_.det_rows && lay_.det_rows>0)
    {
        const int height=lay_.detail.bottom-lay_.detail.top;
        const int thumb=std::max(12,MulDiv(height,lay_.det_rows,(int)row->recent.size()));
        const int top=lay_.detail.top+MulDiv(detail_offset_,height-thumb,(int)row->recent.size()-lay_.det_rows);
        fill_round(g,RECT{lay_.detail.right-3,top,lay_.detail.right,top+thumb},1,pal_.DIM);
    }
}
void App::draw_status(gd::Graphics& g)
{
    const Rgb color=snap_.status_kind==2?pal_.LOSE:snap_.status_kind==1?pal_.GOLD:pal_.DIM;
    RECT left=lay_.status,right=lay_.status;
    left.right=lay_.w/2-8; right.left=lay_.w/2+8;
    text(g,snap_.status,left,color,11);
    std::wstring tail=snap_.err.empty()?W(snap_.source):W(snap_.err);
    if(const TRow* row=selected_row(); row && (sel_side_==0 || activated_) && !row->recent.empty() && lay_.det_rows>0 && snap_.err.empty())
        tail=std::to_wstring(detail_offset_+1)+L"–"+
            std::to_wstring(std::min(detail_offset_+lay_.det_rows,(int)row->recent.size()))+
            L" / "+std::to_wstring(row->recent.size())+L" 场 · 滚轮 / PageUp / PageDown";
    text(g,tail,right,snap_.err.empty()?pal_.DIM:pal_.LOSE,11,false,A_RIGHT);
}
void App::draw_settings(gd::Graphics& g)
{
    gd::SolidBrush shade(gd::Color(170,0,0,0));
    g.FillRectangle(&shade,gd::Rect(0,0,lay_.w,lay_.h));
    fill_round(g,lay_.modal,12,pal_.PANEL);
    stroke_round(g,lay_.modal,12,pal_.BORDER);
    const RECT& m=lay_.modal;
    text(g,L"设置",RECT{m.left+24,m.top+10,m.right-24,m.top+48},pal_.TEXT,20,true);
    {
        GraphicsStateGuard state(g);
        g.SetClip(rect(lay_.modal_body),gd::CombineModeIntersect);
        const wchar_t* labels[]={L"主题",L"背景图片",L"图片适配",L"背景压暗",L"面板跟色",L"窗口透明"};
        for(int i=0;i<6;++i) text(g,labels[i],lay_.labels[i],pal_.DIM,13);
        text(g,prefs_.bg_image.empty()?L"未设置背景图片":W(prefs_.bg_image),lay_.bg_path,pal_.DIM,11);
        text(g,L"授权状态："+lic_line(),lay_.license,activated_?pal_.WIN:pal_.GOLD,13);
        text(g,L"设备码："+W(dev_),lay_.device,pal_.TEXT,13);
        if(const Region* input=region(Hit::LicInput,0))
        {
            RECT label{m.left+24,input->rc.top,input->rc.left-12,input->rc.bottom};
            text(g,L"输入卡密",label,pal_.DIM,13);
            // 部分越过滚动视口时隐藏原生编辑框，保留裁剪后的占位。
            if(!IsWindowVisible(edit_))
            {
                fill_rect(g,input->rc,pal_.PANEL_ALT);
                text(g,L"滚动以显示输入框",input->rc,pal_.DIM,12);
            }
        }
        for(size_t i=modal_start_;i<regs_.size();++i)
        {
            const auto& control=regs_[i];
            if(control.hit!=Hit::LicInput && control.hit!=Hit::SetClose)
                button(g,control,control.label,selected(control.hit,control.arg));
        }
    }
    if(settings_max_>0)
    {
        const int height=lay_.modal_body.bottom-lay_.modal_body.top;
        const int thumb=std::max(16,MulDiv(height,height,414));
        const int y=lay_.modal_body.top+MulDiv(settings_offset_,height-thumb,settings_max_);
        fill_round(g,RECT{m.right-9,y,m.right-6,y+thumb},1,pal_.DIM);
    }
    if(toast_.empty()) text(g,L"设置即时保存 · Esc 关闭 · Tab 切换控件",lay_.notice,pal_.DIM,11);
    if(const Region* close=region(Hit::SetClose,0)) button(g,*close,close->label,false);
}
void App::draw_toast(gd::Graphics& g)
{
    if(toast_.empty() || monotonic_ms()>=toast_at_) return;
    RECT area=lay_.notice;
    if(!settings_)
    {
        const int width=std::min(text_width(g,toast_,12)+32,lay_.w-48);
        area={(lay_.w-width)/2,lay_.h-76,(lay_.w+width)/2,lay_.h-38};
    }
    fill_round(g,area,6,pal_.PANEL_ALT);
    stroke_round(g,area,6,pal_.ACCENT);
    InflateRect(&area,-8,0);
    text(g,toast_,area,pal_.TEXT,12,false,A_CENTER);
}
void App::paint(HDC dc,int width,int height)
{
    if(width<=0 || height<=0) return;
    if(!canvas_.ensure(width,height))
    {
        HBRUSH brush=CreateSolidBrush(RGB((pal_.BG>>16)&255,(pal_.BG>>8)&255,pal_.BG&255));
        RECT area{0,0,width,height}; FillRect(dc,&area,brush); DeleteObject(brush);
        return;
    }
    {
        // End all drawing operations before using this bitmap as a blit source.
        gd::Graphics g(canvas_.raw());
        g.SetPageUnit(gd::UnitPixel);
        g.ScaleTransform(dpi_/96.0f,dpi_/96.0f);
        RECT dirty{};
        if(GetClipBox(dc,&dirty)!=ERROR)
        {
            const float scale=dpi_/96.0f;
            g.SetClip(gd::RectF(dirty.left/scale,dirty.top/scale,
                (dirty.right-dirty.left)/scale,(dirty.bottom-dirty.top)/scale));
        }
        g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gd::TextRenderingHintAntiAliasGridFit);
        bg_draw(g,bg_.get(),lay_.w,lay_.h,prefs_.bg_fit,prefs_.bg_dim,pal_.BG);
        fill_round(g,lay_.info,8,panel_at(lay_.info,pal_.PANEL_ALT));
        RECT headline=lay_.info,season=lay_.info;
        headline.left+=12; headline.right=lay_.info.left+(lay_.info.right-lay_.info.left)/2-8;
        season.left=headline.right+16; season.right-=12;
        text(g,snap_.headline,headline,pal_.TEXT,14,true);
        text(g,snap_.season_line.empty()?W(snap_.season):snap_.season_line,season,pal_.DIM,11,false,A_RIGHT);
        text(g,snap_.procs,lay_.procs,pal_.DIM,11);
        draw_top(g); draw_teams(g); draw_detail(g); draw_status(g);
        if(settings_) draw_settings(g);
        draw_toast(g);
    }
    canvas_.blit(dc);
}
} } // namespace csbox::ui
