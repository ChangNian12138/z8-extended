/* SPDX-License-Identifier: GPL-3.0-only
 * Setup -> Z8 Extensions: one row per module. When extensions are asleep (no card or
 * SAFE.FLAG) the module rows give way to what the user can do about it. */
#include "ext_menu_text.h"
#include "z8_faceprio_abi.h"

static const Z8UiText live = LABEL4("Live Photo", "实况照片", "實況照片", "ライブフォト");
static const Z8UiText film = LABEL4("Film Sim / HDF", "胶片模拟 / HDF", "膠片模擬 / HDF", "フィルム / HDF");
static const Z8UiText lut = LABEL4("3D LUT Grading", "3D LUT 调色", "3D LUT 調色", "3D LUT 調整");
static const Z8UiText slots = LABEL4("C64 Slots", "C64 滤镜槽", "C64 濾鏡槽", "C64 枠");
static const Z8UiText portrait = LABEL4("Portrait Video", "竖屏录像", "直拍錄影", "縦動画モード");
static const Z8UiText sq = LABEL4("Slow & Quick (S&Q)", "慢与快动作 (S&Q)", "慢與快動作 (S&Q)", "スロー&クイック (S&Q)");
static const Z8UiText face = LABEL4("Face Priority & Reg", "人脸优先与注册", "人臉優先與註冊", "顔優先・登録");
static const Z8UiText af = LABEL4("AF Strategy", "对焦策略", "對焦策略", "AF 方式");
static const Z8UiText diag = LABEL4("Diagnostics & Reset", "诊断与恢复默认", "系統與恢復預設", "情報と初期化");
static const Z8UiText asleep = LABEL4("Extensions dormant (0 B)", "扩展已休眠 (0 占用)", "擴展已休眠 (0 佔用)", "全拡張は停止中 (0 B)");
static const Z8UiText make_folder = LABEL4("Create FWEXT/ on Card", "在存储卡创建 FWEXT 目录", "在記憶卡建立 FWEXT 目錄", "カードに FWEXT 作成");
static const Z8UiText delete_flag = LABEL4("Delete SAFE.FLAG & restart", "删除卡上 SAFE.FLAG 后重启", "刪除卡上 SAFE.FLAG 後重啟", "SAFE.FLAG 削除後に再起動");
static const Z8UiText sq_modes[Z8_SQ_MODE_COUNT] = {
    LABEL4("Off",      "关闭",    "關閉",    "OFF"),
    LABEL4("Slow 24p", "慢 24p",  "慢 24p",  "24p"),
    LABEL4("Slow 25p", "慢 25p",  "慢 25p",  "25p"),
    LABEL4("Slow 30p", "慢 30p",  "慢 30p",  "30p"),
    LABEL4("Slow 50p", "慢 50p",  "慢 50p",  "50p"),
    LABEL4("Slow 60p", "慢 60p",  "慢 60p",  "60p"),
    LABEL4("Fast 2x",  "快 2x",   "快 2x",   "2x"),
    LABEL4("Fast 4x",  "快 4x",   "快 4x",   "4x"),
    LABEL4("Fast 8x",  "快 8x",   "快 8x",   "8x"),
    LABEL4("Fast 12x", "快 12x",  "快 12x",  "12x"),
    LABEL4("Fast 24x", "快 24x",  "快 24x",  "24x"),
    LABEL4("Fast 30x", "快 30x",  "快 30x",  "30x"),
};

Z8UI_HELP(h_live, "Record a short video clip\nalongside each photo (Live\nPhoto). Configure format,\nmute, playback key, folder,\nand diagnostics inside.", "拍照时同步记录一段实况短\n视频（Live Photo）。\n进入后可设置格式、静音、\n回放按键、保存目录与日志。", "拍照時同步記錄一段實況短\n片（Live Photo）。\n進入後可設定格式、靜音、\n重播按鍵、儲存目錄與日誌。", "静止画と同時に短い動画（ラ\nイブフォト）を記録します。\n形式、静音、再生ボタン、保\n存先、ログを確認できます。");
Z8UI_HELP(h_film, "Configure Nikon Zf-style film\ngrain and Black/White Mist\nHDF soft-highlight effects\nfor JPEG, NEF preview, and\nLive Photo.", "设置 Zf 风格胶片颗粒与黑\n柔/白柔高光柔化（HDF）。\n支持直出 JPEG、NEF 预览\n图、实况视频与实时取景预\n览。", "設定 Zf 風格膠片顆粒與黑\n柔/白柔高光柔化（HDF）。\n支援直出 JPEG、NEF 預覽\n圖、實況影片與即時取景預\n覽。", "Zf 風グレインとブラック/ホ\nワイトミスト（HDF）を設定\nします。\nJPEG、NEF プレビュー、ライ\nブ動画、ライブビューに対応。");
Z8UI_HELP(h_lut, "Apply custom 3D .cube LUT\ncolor grading to Live View\npreview, saved JPEG photos,\nand Live Photo clips.", "为实时取景、直出 JPEG 照\n片和实况视频应用自定义\n3D LUT 调色。\n可在照片拍摄菜单中选择卡\n内 .cube 文件。", "為即時取景、直出 JPEG 照\n片和實況影片套用自訂 3D\nLUT 調色。\n可在照片拍攝選單中選擇卡\n內 .cube 檔案。", "カスタム 3D LUT（.cube）を\nライブビュー、JPEG、ライブ\n動画に適用します。\nLUT ファイルは静止画撮影メ\nニューで選びます。");
Z8UI_HELP(h_slots, "Expand Custom Picture\nControls (C1-C9) up to 32 or\n64 card-backed slots so you\ncan carry more NP3 recipes.", "将自定义优化校准（C1-C9）\n从 9 个扩展到 32 或 64\n个。\n超出的配方自动存储在存储\n卡上，方便随身携带更多\nNP3 预设。", "將自訂優化校準（C1-C9）\n從 9 個擴展到 32 或 64\n個。\n超出的配方自動儲存在記憶\n卡上，方便攜帶更多 NP3\n預設。", "カスタムピクチャーコントロ\nール（C1-C9）を 32 または\n64 個へ拡張します。\n拡張スロットはカードに保存\nされます。");
Z8UI_HELP(h_vertical, "Allow vertical-orientation\nmovie recording and metadata\ntagging when holding the Z8\nin portrait orientation.", "竖持相机拍摄视频时启用竖\n屏录制与方向标记。\n开启后竖拍素材导入剪辑软\n件无需手动旋转。", "直持相機拍攝影片時啟用直\n向錄製與方向標記。\n開啟後直拍素材匯入剪輯軟\n體無需手動旋轉。", "縦位置での動画撮影と縦向き\nメタデータ記録を有効にしま\nす。\n編集ソフトで回転せずに扱え\nます。");
Z8UI_HELP(h_sq, "Record Slow & Quick (S&Q)\nmotion movies with selectable\nspeed multipliers and\ncustomizable g1/g2 shortcuts.", "开启视频慢动作与快动作\n（S&Q）录制。\n开启后可在视频拍摄菜单及\ng1/g2 快捷键中随时切换慢\n放或快放倍率。", "開啟影片慢動作與快動作\n（S&Q）錄製。\n開啟後可在影片拍攝選單及\ng1/g2 快捷鍵中隨時切換慢\n放或快放倍率。", "スロー＆クイック（S&Q）動\n画を有効にします。\n動画撮影メニューや g1/g2\nボタンから倍率を切り替えら\nれます。");
Z8UI_HELP(h_face, "Register up to 8 VIP faces\nfor priority AF in both Photo\nand Video (Core 2 Slot 35 +\nBODYNP). Recognized VIPs get\na blue focus box.", "注册最多 8 位重要人物\n（VIP），拍照与视频模式\n均可在人群中优先对焦并显\n示蓝色识别框（Core2 副路\n+ 人体续追）。\n支持拍照/相册注册、自动\n学习与灵敏度调整。", "註冊最多 8 位重要人物\n（VIP），拍照與影片模式\n均可在人群中優先對焦並顯\n示藍色識別框（Core2 副路\n+ 人體續追）。\n支援拍照/相簿註冊、自動\n學習與靈敏度調整。", "最大 8 名の VIP 顔を登録し、\n静止画・動画の両方で優先\nAF と青枠追尾を行います。\n撮影/画像登録、自動学習、\n感度調整に対応。");
Z8UI_HELP(h_af, "Tune AI subject tracking, AF\nstyle, occlusion coasting and\nCore 2 HD Sub-NPU zoom (Photo\nAuto & People / Video People).", "调整扩展 AI 追焦策略、追\n焦风格、防背景抢焦，以及\n副路高清加速（照片自动与\n人物 / 视频人物）。", "調整擴展 AI 追焦策略、追\n焦風格、防背景搶焦，以及\n副路高清加速（相片自動與\n人物 / 影片人物）。", "拡張 AI 追尾、AF スタイル、\n背景抜け防止、Core2 高画質\n補助（静止画の自動・人物/\n動画人物）を設定します。");
Z8UI_HELP(h_diag, "Inspect firmware version,\nconfig save counts, module\nstatus, or reset all\nextension settings back to\ndefaults.", "查看扩展固件版本、配置保\n存记录、各模块运行状态，\n或一键将全部扩展设置恢复\n为默认值。", "檢視擴展韌體版本、設定儲\n存記錄、各模組運作狀態，\n或一鍵將全部擴展設定恢復\n為預設值。", "拡張バージョン、設定保存回\n数、各モジュールの状態確認、\nおよび拡張設定の初期化を行\nいます。");
Z8UI_HELP(h_safe, "Safe Bypass is active: all\nextension hooks are dormant\nand the camera runs as stock\nfirmware.", "当前处于安全旁路模式：全\n部扩展功能均已暂停，相机\n完全按原厂固件逻辑运行。", "目前處於安全旁路模式：全\n部擴展功能均已暫停，相機\n完全按原廠韌體邏輯運作。", "セーフバイパス動作中です。\nすべての拡張機能は停止し、\n純正ファームウェアと同様に\n動作します。");
Z8UI_HELP(h_folder, "Create the FWEXT folder on\nthe active memory card so\nextension configs and AI\nmodels can load\nautomatically.", "在当前存储卡根目录创建\nFWEXT 文件夹。\n创建后即可自动加载扩展配\n置文件与 AI 模型。", "在目前記憶卡根目錄建立\nFWEXT 資料夾。\n建立後即可自動載入擴展設\n定檔與 AI 模型。", "カードに FWEXT フォルダー\nを作成します。\n作成すると拡張設定と AI モ\nデルが有効になります。");
Z8UI_HELP(h_flag, "SAFE.FLAG was detected on the\ncard, forcing safe bypass.\nDelete SAFE.FLAG on a\ncomputer and restart to\nre-enable extensions.", "检测到存储卡存在\nSAFE.FLAG，已强制进入安\n全旁路。\n请用电脑删除卡内\nSAFE.FLAG 后重启相机以恢\n复扩展。", "偵測到記憶卡存在\nSAFE.FLAG，已強制進入安\n全旁路。\n請用電腦刪除卡內\nSAFE.FLAG 後重啟相機以恢\n復擴展。", "カード上の SAFE.FLAG によ\nり安全停止中です。\nPC で SAFE.FLAG を削除して\n再起動してください。");

static uint8_t when_awake(const ExtSnapshot *s)  { return s->safe_bypass ? Z8UI_HIDE : Z8UI_SHOW; }
static uint8_t when_asleep(const ExtSnapshot *s) { return s->safe_bypass ? Z8UI_SHOW : Z8UI_HIDE; }
static uint8_t when_flag(const ExtSnapshot *s) {
    return s->safe_bypass && s->bypass_reason == Z8_NF_BYPASS_SAFE_FLAG ? Z8UI_SHOW : Z8UI_HIDE;
}
static uint8_t when_no_folder(const ExtSnapshot *s) {
    return s->safe_bypass && s->bypass_reason != Z8_NF_BYPASS_SAFE_FLAG ? Z8UI_SHOW : Z8UI_HIDE;
}

static void apply_portrait(ExtSnapshot *s) { ext_cfg_apply_portrait(s->portrait_on); }
static void run_make_folder(ExtSnapshot *s) { (void)s; ext_cfg_request_action(Z8_NF_ACT_INIT_DIR); }

static void show_film(const ExtSnapshot *s, Z8UiLine *l) {
    int on = (s->fs_cfg.film_style == Z8_STYLE_NIKON_ZF && s->fs_cfg.zf_intensity > 0u) || s->fs_cfg.hdf_level > 0u;
    z8ui_put(l, on ? &z8ui_on : &z8ui_off);
}
static void show_slots(const ExtSnapshot *s, Z8UiLine *l) {
    z8ui_put_u32(l, s->c64_limit ? s->c64_limit : 9u);
    z8ui_put_ascii(l, s->active_drive == 2u ? " (B:)" : " (A:)");
}
static void show_sq(const ExtSnapshot *s, Z8UiLine *l) {
    uint32_t mode = s->sq_mode < Z8_SQ_MODE_COUNT ? s->sq_mode : 0u;
    z8ui_put(l, !s->sq_master_on ? &z8ui_off : mode ? &sq_modes[mode] : &z8ui_on);
}
static void show_face(const ExtSnapshot *s, Z8UiLine *l) {
    z8ui_put(l, s->fp_mode == Z8_FP_MODE_REID      ? &k_fp_m_reid :
                s->fp_mode == Z8_FP_MODE_LEFTMOST  ? &k_fp_m_left :
                s->fp_mode == Z8_FP_MODE_RIGHTMOST ? &k_fp_m_right : &z8ui_off);
    if (s->fp_person_count) {
        z8ui_put_ascii(l, " ("); z8ui_put_u32(l, s->fp_person_count); z8ui_put_ascii(l, ")");
    }
}
static void show_af(const ExtSnapshot *s, Z8UiLine *l) {
    z8ui_put(l, s->af_master_on ? &k_af_strategy[s->af_b1_feat_mask >> Z8_AF_STRATEGY_SHIFT] : &z8ui_off);
}

#ifdef Z8_UI_PLUGIN_MANAGER
static const Z8UiText plugins = LABEL4("UI Plugins", "UI 插件管理", "UI 插件管理", "UI プラグイン");
Z8UI_HELP(h_plugins, "Choose UI plugins for the\nmonitor and viewfinder.\nSave to keep your changes.", "分别设置背屏和取景器的\n插件。选择保存配置，重启\n后继续使用。", "分別設定螢幕和觀景窗的\n插件。儲存設定後，重新\n啟動時繼續使用。", "モニターとファインダーの\n表示を個別に設定します。\n設定を保存してください。");
#endif

static const Z8UiRow rows[] = {
    Z8UI_LINK(live, h_live, LIVE, Z8UI_FIELD(live_req), .state = when_awake),
    Z8UI_LINK(film, h_film, FILMSIM, .value = show_film, .state = when_awake),
    Z8UI_LINK(lut, h_lut, LUT, Z8UI_FIELD(lut_state.master_on), .state = when_awake),
    Z8UI_LINK(slots, h_slots, C64, .value = show_slots, .state = when_awake),
    Z8UI_TOGGLE(portrait, h_vertical, portrait_on, apply_portrait, .state = when_awake),
    Z8UI_LINK(sq, h_sq, SQ, .value = show_sq, .state = when_awake),
    Z8UI_LINK(face, h_face, FACEPRIO, .value = show_face, .state = when_awake),
    Z8UI_LINK(af, h_af, AF_OPT, .value = show_af, .state = when_awake),
#ifdef Z8_UI_PLUGIN_MANAGER
    Z8UI_LINK(plugins, h_plugins, PLUGINS, .state = when_awake),
#endif
    Z8UI_INFO(asleep, h_safe, .state = when_asleep),
    Z8UI_INFO(delete_flag, h_flag, .state = when_flag),
    Z8UI_ACTION(make_folder, h_folder, run_make_folder, .state = when_no_folder),
    Z8UI_LINK(diag, h_diag, DIAG),
    { .kind = Z8UI_KIND_BACK, .label = &z8ui_back },
};
Z8UI_DEFINE_PAGE(root, ROOT, rows);
