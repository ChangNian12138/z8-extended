/* SPDX-License-Identifier: GPL-3.0-only
 * Setup -> Z8 Extensions -> Film Sim / HDF. */
#include "z8_ui.h"

static const Z8UiText grain = LABEL4("Film Grain", "胶片颗粒", "膠片顆粒", "グレイン効果");
static const Z8UiText strength = LABEL4("Grain Strength", "颗粒强度", "顆粒強度", "グレイン強度");
static const Z8UiText size = LABEL4("Grain Size", "颗粒尺寸", "顆粒尺寸", "グレインサイズ");
static const Z8UiText sharpness = LABEL4("Grain Sharpness", "颗粒锐度", "顆粒銳度", "グレインシャープ");
static const Z8UiText hdf = LABEL4("Optical HDF", "光学柔焦 HDF", "光學柔焦 HDF", "HDF 効果");
static const Z8UiText hdf_style = LABEL4("HDF Style", "光学柔焦风格", "光學柔焦風格", "HDF スタイル");
static const Z8UiText scope = LABEL4("Apply Mode", "应用模式", "套用模式", "適用モード");
static const Z8UiText raw = LABEL4("RAW (NEF) Preview", "RAW 预览应用", "RAW 預覽套用", "RAW プレビュー");
static const Z8UiText live = LABEL4("Live Link", "实况视频联动", "實況影片聯動", "ライブ連動");
static const Z8UiText preview = LABEL4("Live View Preview", "取景实时预览", "取景即時預覽", "ライブプレビュー");
static const Z8UiText engine = LABEL4("XM6 Engine", "XM6 加速", "XM6 加速", "XM6 エンジン");
static const Z8UiText self_test = LABEL4("XM6 Self-Test", "XM6 硬件自检", "XM6 硬體自檢", "XM6 テスト");

Z8UI_HELP(h_grain, "Toggle Nikon Zf-style organic\nfilm grain on JPEG/HEIF\nphotos. Adjust intensity,\nsize, and edge sharpness\nbelow.", "开启或关闭 Zf 风格胶片颗\n粒效果。\n开启后可在下方微调颗粒强\n度、颗粒大小与边缘锐度。", "開啟或關閉 Zf 風格膠片顆\n粒效果。\n開啟後可在下方微調顆粒強\n度、顆粒大小與邊緣銳度。", "Zf 風フィルムグレインのオ\nン/オフを切り替えます。\n強さ、大きさ、輪郭を下で調\n整できます。");
Z8UI_HELP(h_strength, "Set film grain visibility\nfrom 0 (Off) to 6\n(Strongest). Values 2-3 give\na natural 35mm film look.", "调节颗粒明显程度（0 为关\n闭，数值越大颗粒越强）。\n日常推荐 2-3 档，接近自\n然胶片质感。", "調節顆粒明顯程度（0 為關\n閉，數值越大顆粒越強）。\n日常建議 2-3 檔，接近自\n然膠片質感。", "グレインの強さを 0（OFF）\n〜 6 で調整します。\n自然な仕上がりには 2〜3 が\n目安です。");
Z8UI_HELP(h_size, "Choose grain particle size\nfrom fine (1) to coarse (3)\nto match high-ISO film\nstocks.", "调整颗粒粗细程度（1 细腻，\n3 粗大）。\n数值越大颗粒感越重，适合\n复古高感风格。", "調整顆粒粗細程度（1 細膩，\n3 粗大）。\n數值越大顆粒感越重，適合\n復古高感風格。", "グレイン粒子の大きさを 1\n（細）〜 3（粗）から選びま\nす。");
Z8UI_HELP(h_sharp, "Switch between classic\nsoft-edged Zf grain and\ncrisper, higher-acutance\ngrain texture.", "选择颗粒边缘质感：原版柔\n和过渡，或更清晰锐利的颗\n粒轮廓。", "選擇顆粒邊緣質感：原版柔\n和過渡，或更清晰銳利的顆\n粒輪廓。", "グレインの輪郭を標準（ソフ\nト）またはシャープから選び\nます。");
Z8UI_HELP(h_hdf, "Apply Highlight Diffusion\nFilter (HDF) bloom to bright\nlight sources. Start with Low\nfor portraits or night\nscenes.", "为画面高光与点光源添加柔\n焦光晕（HDF）。\n建议人像或夜景先从弱档开\n始，避免高光过度溢出。", "為畫面高光與點光源加入柔\n焦光暈（HDF）。\n建議人像或夜景先從弱檔開\n始，避免高光過度溢出。", "ハイライト拡散（HDF）で強\nい光源を柔らかくにじませま\nす。\n人物や夜景は弱から試すのが\nおすすめです。");
Z8UI_HELP(h_mist, "Black Mist preserves shadow\ncontrast and adds subtle\nhalation; White Mist lifts\nshadows for a dreamy look.", "切换柔光滤镜风格：\n黑柔保留暗部反差、仅柔和\n强高光；\n白柔整体降低对比度，画面\n更梦幻柔和。", "切換柔光濾鏡風格：\n黑柔保留暗部反差、僅柔和\n強高光；\n白柔整體降低對比度，畫面\n更夢幻柔和。", "黒ミストは暗部のコントラス\nトを保ち光源を柔らかくしま\nす。\n白ミストは全体を淡くソフト\nに仕上げます。");
Z8UI_HELP(h_scope, "Apply one global Film/HDF\nsetting across all Picture\nControls, or store separate\nsettings per NP3 slot.", "设置生效范围：\n全局共用同一套颗粒/柔光\n参数，或为每个自定义优化\n校准（NP3）单独保存参数。", "設定生效範圍：\n全域共用同一套顆粒/柔光\n參數，或為每個自訂優化校\n準（NP3）單獨儲存參數。", "全ピクチャーコントロール共\n通で適用するか、NP3 ごとに\n個別保存するかを選びます。");
Z8UI_HELP(h_raw, "Apply Film/HDF effects to the\nembedded NEF preview image\nonly. Raw sensor data remains\n100% untouched.", "决定是否把颗粒/柔光写入\nRAW（NEF）内嵌预览图。\n注意：RAW 原始传感数据始\n终 100% 保持无损。", "決定是否把顆粒/柔光寫入\nRAW（NEF）內嵌預覽圖。\n注意：RAW 原始感測資料始\n終 100% 保持無損。", "NEF 内のプレビュー画像にの\nみ効果を反映します。\nRAW 生データ自体は一切変更\nされません。");
Z8UI_HELP(h_flive, "Also apply active Film Grain\nand HDF settings to Live\nPhoto video clips so stills\nand clips match.", "开启后同步将胶片颗粒与柔\n光效果应用到实况短视频，\n使动态画面与静态照片观感\n一致。", "開啟後同步將膠片顆粒與柔\n光效果套用到實況短片，使\n動態畫面與靜態照片觀感一\n致。", "ライブ動画にも同じグレイン\n/HDF を適用し、静止画と見\nた目を揃えます。");
Z8UI_HELP(h_preview, "Show a real-time WYSIWYG\npreview of grain and HDF\neffects in Live View and EVF\nbefore pressing the shutter.", "开启后在屏幕和取景器中实\n时预览颗粒与柔光效果（所\n见即所得），方便拍摄前判\n断强度。", "開啟後在螢幕和觀景器中即\n時預覽顆粒與柔光效果（所\n見即所得），方便拍攝前判\n斷強度。", "撮影前のライブビュー/EVF\nにグレインや HDF の効果を\nリアルタイム表示します。");
Z8UI_HELP(h_engine, "Auto uses the CEVA-XM6 DSP\naccelerator for fast\nprocessing and falls back to\nARM safely; ARM Only disables\nDSP.", "选择图像处理引擎：\n自动模式优先调用 XM6 协\n处理器加速（异常自动回退\nARM）；\n仅 ARM 模式关闭协处理器，\n便于对比排查。", "選擇影像處理引擎：\n自動模式優先呼叫 XM6 協\n處理器加速（異常自動回退\nARM）；\n僅 ARM 模式關閉協處理器，\n便於對比排查。", "自動は XM6 DSP で高速処理\nし異常時は ARM へ自動切替\nします。\nARM のみは DSP を使わずに\n処理します。");
Z8UI_HELP(h_test, "Run a built-in bit-exact\nself-test on the CEVA-XM6 DSP\nkernels and show the pass\nmask.", "运行内置 XM6 协处理器自\n检，逐比特比对 DSP 与\nARM 结果并显示通过项数\n（4/4 为完全正常）。", "執行內建 XM6 協處理器自\n檢，逐位元比對 DSP 與\nARM 結果並顯示通過項數\n（4/4 為完全正常）。", "XM6 DSP の内蔵セルフテスト\nを実行し、ARM とのビット一\n致結果を表示します。");

static const Z8UiOption grains[] = {
    { Z8_STYLE_OFF, LABEL4("Off", "关闭", "關閉", "OFF") },
    { Z8_STYLE_NIKON_ZF, LABEL4("Zf Grain", "Zf 颗粒", "Zf 顆粒", "Zf グレイン") },
};
static const Z8UiOption sizes[] = {
    { 1u, LABEL4("Small", "小", "小", "小") },
    { 2u, LABEL4("Medium", "中", "中", "中") },
    { 3u, LABEL4("Large", "大", "大", "大") },
};
static const Z8UiOption sharpnesses[] = {
    { 0u, LABEL4("Zf Exact", "Zf 原版", "Zf 原版", "Zf 標準") },
    { 1u, LABEL4("Sharp", "清晰", "清晰", "シャープ") },
};
static const Z8UiOption levels[] = {
    { 0u, LABEL4("Off", "关闭", "關閉", "OFF") },
    { 1u, LABEL4("Weak", "弱", "弱", "弱") },
    { 2u, LABEL4("Medium", "中", "中", "中") },
    { 3u, LABEL4("Strong", "强", "強", "強") },
};
static const Z8UiOption mists[] = {
    { Z8_HDF_STYLE_STANDARD, LABEL4("Standard", "标准", "標準", "標準") },
    { Z8_HDF_STYLE_BLACK_MIST, LABEL4("Black Mist", "黑柔 (通透)", "黑柔 (通透)", "ブラックミスト") },
    { Z8_HDF_STYLE_WHITE_MIST, LABEL4("White Mist", "白柔 (柔雾)", "白柔 (柔和)", "ホワイトミスト") },
};
static const Z8UiOption scopes[] = {
    { 0u, LABEL4("Global", "全局", "全局", "全体") },
    { 1u, LABEL4("Per-NP3", "按预设自动", "按預設自動", "ピクチャー別") },
};
static const Z8UiOption raws[] = {
    { Z8_RAW_APPLY_OFF, LABEL4("Off", "关闭", "關閉", "OFF") },
    { Z8_RAW_APPLY_HDF_ONLY, LABEL4("HDF Only", "仅 HDF", "僅 HDF", "HDF のみ") },
    { Z8_RAW_APPLY_HDF_GRAIN, LABEL4("HDF + Grain", "HDF + 颗粒", "HDF + 顆粒", "HDF + グレイン") },
};
static const Z8UiOption engines[] = {
    { 0u, LABEL4("Auto", "自动", "自動", "オート") },
    { 1u, LABEL4("ARM Only", "仅 ARM", "僅 ARM", "ARM のみ") },
};
static const Z8UiOption results[] = {
    { Z8_NF_XM6_DIAG_IDLE, LABEL4("Run", "点击运行", "按 OK 執行", "実行") },
    { Z8_NF_XM6_DIAG_RUNNING, LABEL4("Running...", "测试中...", "測試中...", "実行中...") },
    { Z8_NF_XM6_DIAG_PASS, LABEL4("PASS 4/4", "通过 4/4", "通過 4/4", "合格 4/4") },
    { Z8_NF_XM6_DIAG_FAIL, LABEL4("FAIL", "失败", "失敗", "失敗") },
};

static void apply(ExtSnapshot *s) { ext_cfg_apply_filmsim(&s->fs_cfg); }
static void run_test(ExtSnapshot *s) { (void)s; ext_cfg_request_action(Z8_NF_ACT_XM6_DIAG); }

/* Grain on means a strength above 0, and the other way round. */
static void apply_grain(ExtSnapshot *s) {
    if (s->fs_cfg.film_style == Z8_STYLE_NIKON_ZF && s->fs_cfg.zf_intensity == 0u) s->fs_cfg.zf_intensity = 3u;
    apply(s);
}
static void apply_strength(ExtSnapshot *s) {
    s->fs_cfg.film_style = s->fs_cfg.zf_intensity ? Z8_STYLE_NIKON_ZF : Z8_STYLE_OFF;
    apply(s);
}

static const Z8UiRow rows[] = {
    Z8UI_BACK,
    Z8UI_CHOICE(grain, h_grain, fs_cfg.film_style, apply_grain, grains),
    Z8UI_NUMBER(strength, h_strength, fs_cfg.zf_intensity, apply_strength, 0u, Z8_ZF_INTENSITY_MAX),
    Z8UI_CHOICE(size, h_size, fs_cfg.zf_size, apply, sizes),
    Z8UI_CHOICE(sharpness, h_sharp, fs_cfg.zf_blur_mode, apply, sharpnesses),
    Z8UI_CHOICE(hdf, h_hdf, fs_cfg.hdf_level, apply, levels),
    Z8UI_CHOICE(hdf_style, h_mist, fs_cfg.hdf_style, apply, mists),
    Z8UI_CHOICE(scope, h_scope, fs_cfg.apply_mode, apply, scopes),
    Z8UI_CHOICE(raw, h_raw, fs_cfg.raw_apply, apply, raws),
    Z8UI_TOGGLE(live, h_flive, fs_cfg.live_link, apply),
    Z8UI_TOGGLE(preview, h_preview, fs_cfg.wysiwyg_preview, apply),
    Z8UI_CHOICE(engine, h_engine, fs_cfg.xm6_mode, apply, engines),
    Z8UI_ACTION(self_test, h_test, run_test, Z8UI_FIELD(xm6_diag_state), Z8UI_OPTIONS(results)),
};
Z8UI_DEFINE_PAGE(filmsim, ROOT, rows);
