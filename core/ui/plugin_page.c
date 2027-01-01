/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef Z8_UI_PLUGIN_MANAGER
#include "z8_ui.h"
#include "z8_plugin_store.h"
#include "z8_registry.h"

static const Z8UiText lcd = LABEL4("Monitor", "背屏", "螢幕", "モニター");
static const Z8UiText evf = LABEL4("Viewfinder", "取景器 EVF", "觀景窗 EVF", "ファインダー");
static const Z8UiText pause_ui = LABEL4("Bypass all UI plugins", "全局安全旁路", "全部暫停", "全て一時停止");
static const Z8UiText save = LABEL4("Save settings", "保存配置", "儲存設定", "設定を保存");
static const Z8UiText changed = LABEL4("Unsaved", "未保存", "未儲存", "未保存");
static const Z8UiText busy = LABEL4("Saving", "保存中", "儲存中", "保存中");
static const Z8UiText failed = LABEL4("Retry", "失败，请重试", "失敗，請重試", "再試行");
static const Z8UiText saved = LABEL4("Saved", "已保存", "已儲存", "保存済み");
static const Z8UiText native = LABEL4("Default", "原厂", "預設", "初期設定");
static const Z8UiText waiting = LABEL4("Loading", "读取中", "讀取中", "読込中");
static const Z8UiText select_ui = LABEL4("Choose UI", "选择界面", "選擇介面", "表示を選択");
static const Z8UiText ui = LABEL4("UI", "界面", "介面", "表示");
static const Z8UiText next = LABEL4("More UIs", "更多界面", "更多介面", "次のページ");
static const Z8UiText rows = LABEL4("Extension rows", "扩展菜单", "擴展選單", "拡張メニュー");
static const Z8UiText cross = LABEL4("Focus crosshair", "十字对焦框", "十字對焦框", "十字フォーカス枠");
static const Z8UiText reset_lcd = LABEL4("Restore monitor", "背屏恢复原厂", "螢幕恢復預設", "モニターを初期化");
static const Z8UiText reset_evf = LABEL4("Restore viewfinder", "取景器恢复原厂", "觀景窗恢復預設", "ファインダーを初期化");

Z8UI_HELP(h_screen, "Choose a UI for this screen.\nExtra plugins are separate.", "选择这块屏幕的界面。\n扩展菜单和十字框可分别\n开启或关闭。", "選擇此螢幕的介面。\n擴展選單與十字框可分別\n開啟或關閉。", "表示先ごとに設定します。\n拡張表示は個別に選べます。");
Z8UI_HELP(h_choose, "Press OK to select a UI.\nAn asterisk marks your\nchoice. Return and save.", "按 OK 选择界面，星号表示\n当前选择。未支持的页面\n沿用原厂。返回后保存。", "按 OK 選擇介面，星號表示\n目前選擇。返回後儲存。", "OK で表示を選びます。\n戻って保存してください。");
Z8UI_HELP(h_pause, "Stop UI plugins on both\ndisplays. Keep selections.\nTurn off to resume.", "暂停两屏全部 UI 插件，\n保留各自的选择。关闭旁路\n可恢复。不影响拍摄设置。", "暫停全部 UI 插件，保留\n原有設定。關閉即可恢復。", "両方の表示を一時停止。\n選択した設定は保持され\nます。オフで再開します。");
Z8UI_HELP(h_save, "Save both displays and\nbypass to the card. Wait\nfor Saved before shutdown.", "保存两屏设置和旁路状态\n到存储卡。显示已保存后\n再关机。", "將兩個顯示設定及暫停狀態\n儲存至記憶卡。顯示已儲存\n後再關機。", "両方の設定をカードに保存。\n保存後に電源を切って\nください。");
Z8UI_HELP(h_toggle, "Press OK to toggle. Save\nchanges for next startup.\nBypass takes priority.", "按 OK 开启或关闭。\n全局旁路优先。保存配置后\n重启仍有效。", "按 OK 開啟或關閉。\n全部暫停優先。儲存設定後\n重新啟動仍有效。", "OK でオンとオフを切替。\n一時停止が優先されます。\n設定を保存してください。");
Z8UI_HELP(h_reset, "Turn off all plugins on\nthis display only. Save\nto keep this change.", "仅关闭这块屏幕的插件。\n另一块屏幕不变。\n选择保存配置可保留更改。", "只關閉此顯示的插件。\n其他設定不變。\n儲存後保留變更。", "この表示先のみオフに\nします。設定を保存して\nください。");

static uint8_t available(const ExtSnapshot *s) {
    unsigned v = zp_store_get(zp_menu_store());
    return !s->safe_bypass && (v & (ZP_READY | ZP_PENDING)) == ZP_READY ? Z8UI_SHOW : Z8UI_GREY;
}
static void status(const ExtSnapshot *s, Z8UiLine *l) {
    (void)s;
    unsigned v = zp_store_get(zp_menu_store());
    z8ui_put(l, !(v & ZP_READY) ? &waiting : v & ZP_PENDING ? &busy : v & ZP_ERROR ? &failed :
             v & ZP_DIRTY ? &changed : v & ZP_SAVED ? &saved : &native);
}
/* Iterate the host's actual registrations. Neither order nor display
 * names are part of the persisted identity. Missing owners stay native. */
static const ZpRegistration *at(unsigned index) {
    const ZpRegistry *r = zp_menu_registry();
    if (!r) return NULL;
    for (unsigned i = 0; i < r->count; ++i) {
        const ZpRegistration *p = r->table + i;
        if (p->scope != ZP_PAGE || p->id == 2 || p->id == 3 || !p->name || !p->name[0]) continue;
        if (!index--) return p;
    }
    return NULL;
}
static const ZpRegistration *selected(unsigned screen) {
    unsigned id = zp_store_id(zp_store_get(zp_menu_store()), screen);
    const ZpRegistration *p;
    for (unsigned i = 0; id && (p = at(i)); ++i)
        if (p->id == id) return p;
    return NULL;
}
static void chosen(Z8UiLine *l, unsigned screen) {
    const ZpRegistration *p = selected(screen);
    if (p) z8ui_put_wide(l, p->name);
    else z8ui_put(l, &native);
}
static void count(Z8UiLine *l, unsigned screen) {
    unsigned m = zp_store_mask(zp_store_get(zp_menu_store()), screen);
    unsigned n = ((m >> 1) & 1) + ((m >> 2) & 1);
    chosen(l, screen);
    if (n) { z8ui_put_ascii(l, " +"); z8ui_put_u32(l, n); }
}
static void show_lcd(const ExtSnapshot *s, Z8UiLine *l) { (void)s; chosen(l, 0); }
static void show_evf(const ExtSnapshot *s, Z8UiLine *l) { (void)s; chosen(l, 1); }
static void count_lcd(const ExtSnapshot *s, Z8UiLine *l) { (void)s; count(l, 0); }
static void count_evf(const ExtSnapshot *s, Z8UiLine *l) { (void)s; count(l, 1); }
#define ACTION(name, screen, code) \
    static void name(ExtSnapshot *s) { \
        if (!s->safe_bypass) (void)zp_store_action(zp_menu_store(), screen, code); \
    }
#define TOGGLE(name, screen, code, bit) \
    ACTION(name, screen, code) \
    static void name##_value(const ExtSnapshot *s, Z8UiLine *l) { \
        (void)s; z8ui_put(l, (zp_store_get(zp_menu_store()) & (bit)) ? &z8ui_on : &z8ui_off); \
    }
TOGGLE(pause_all, 0, ZP_TOGGLE_BYPASS, ZP_MENU_BYPASS)
TOGGLE(lcd_lines, 0, 2, 2u)
TOGGLE(lcd_cross, 0, 3, 4u)
TOGGLE(evf_lines, 1, 2, 2u << 8)
TOGGLE(evf_cross, 1, 3, 4u << 8)
ACTION(clear_lcd, 0, ZP_RESTORE)
ACTION(clear_evf, 1, ZP_RESTORE)
ACTION(save_all, 0, ZP_SAVE)
#define SWITCH(label, name) Z8UI_ACTION(label, h_toggle, name, .value = name##_value, .state = available)
#define SAVE_ROW Z8UI_ACTION(save, h_save, save_all, .value = status, .state = available)
static const Z8UiRow plugin_rows[] = {
    Z8UI_BACK,
    Z8UI_LINK(lcd, h_screen, PLUGIN_LCD, .value = count_lcd),
    Z8UI_LINK(evf, h_screen, PLUGIN_EVF, .value = count_evf),
    Z8UI_ACTION(pause_ui, h_pause, pause_all, .value = pause_all_value, .state = available),
    SAVE_ROW
};
static const Z8UiRow lcd_rows[] = {
    Z8UI_BACK, Z8UI_LINK(select_ui, h_choose, PICK_LCD, .value = show_lcd, .state = available), SWITCH(rows, lcd_lines), SWITCH(cross, lcd_cross),
    Z8UI_ACTION(reset_lcd, h_reset, clear_lcd, .state = available), SAVE_ROW
};
static const Z8UiRow evf_rows[] = {
    Z8UI_BACK, Z8UI_LINK(select_ui, h_choose, PICK_EVF, .value = show_evf, .state = available), SWITCH(rows, evf_lines), SWITCH(cross, evf_cross),
    Z8UI_ACTION(reset_evf, h_reset, clear_evf, .state = available), SAVE_ROW
};
Z8UI_DEFINE_PAGE(plugins, ROOT, plugin_rows);
Z8UI_DEFINE_PAGE(plugin_lcd, PLUGINS, lcd_rows);
Z8UI_DEFINE_PAGE(plugin_evf, PLUGINS, evf_rows);

/* Native lists have fifteen slots. Keep Back, native and paging in
 * fixed positions, then fill the remaining slots from the registry. */
enum { PER_PAGE = EXT_CHILD_ROWS - 3 };
_Static_assert(PER_PAGE == 12, "update the picker row list");
static const ZpRegistration *choice(unsigned screen, unsigned row) {
    ZpStore *store = zp_menu_store();
    return store && row ? at(store->page_offset[screen] + row - 1) : NULL;
}
static void pick(unsigned screen, unsigned row, const ExtSnapshot *s) {
    const ZpRegistration *p = choice(screen, row);
    if (available(s) == Z8UI_SHOW && (!row || p))
        (void)zp_store_choose(zp_menu_store(), screen, p ? p->id : 0);
}
static void show_choice(unsigned screen, unsigned row, Z8UiLine *l) {
    const ZpRegistration *p = choice(screen, row);
    if (p) z8ui_put_wide(l, p->name);
    else z8ui_put(l, &native);
    if (selected(screen) == p) z8ui_put_ascii(l, " *");
}
static uint8_t paging(const ExtSnapshot *s) {
    return at(PER_PAGE) ? available(s) : Z8UI_HIDE;
}
static void more(unsigned screen, ExtSnapshot *s) {
    if (paging(s) != Z8UI_SHOW) return;
    uint32_t *offset = zp_menu_store()->page_offset + screen;
    *offset = at(*offset + PER_PAGE) ? *offset + PER_PAGE : 0;
}
static void more_lcd(ExtSnapshot *s) { more(0, s); }
static void more_evf(ExtSnapshot *s) { more(1, s); }

#define CHOICE(t, i) \
    static uint8_t state_##t##_##i(const ExtSnapshot *s) { \
        return (i && !choice(t, i)) ? Z8UI_HIDE : available(s); \
    } \
    static void press_##t##_##i(ExtSnapshot *s) { pick(t, i, s); } \
    static void text_##t##_##i(const ExtSnapshot *s, Z8UiLine *l) { (void)s; show_choice(t, i, l); }
#define EACH(f, t) f(t,1) f(t,2) f(t,3) f(t,4) f(t,5) f(t,6) f(t,7) f(t,8) f(t,9) f(t,10) f(t,11) f(t,12)
CHOICE(0,0) EACH(CHOICE, 0)
CHOICE(1,0) EACH(CHOICE, 1)
#define OPTION(t, i) Z8UI_ACTION(ui, h_choose, press_##t##_##i, .state = state_##t##_##i, .value = text_##t##_##i),
static const Z8UiRow lcd_pick_rows[] = {
    Z8UI_BACK, OPTION(0,0)
    Z8UI_ACTION(next, h_choose, more_lcd, .state = paging),
    EACH(OPTION, 0)
};
static const Z8UiRow evf_pick_rows[] = {
    Z8UI_BACK, OPTION(1,0)
    Z8UI_ACTION(next, h_choose, more_evf, .state = paging),
    EACH(OPTION, 1)
};
Z8UI_DEFINE_PAGE(pick_lcd, PLUGIN_LCD, lcd_pick_rows);
Z8UI_DEFINE_PAGE(pick_evf, PLUGIN_EVF, evf_pick_rows);
#endif
