/* SPDX-License-Identifier: GPL-3.0-only
 * Setup -> Z8 Extensions -> Live Photo, and its format list. */
#include "z8_ui.h"

static const Z8UiText capture = LABEL4("Live Capture", "实况开关", "實況開關", "ライブ撮影");
static const Z8UiText format = LABEL4("Live Format", "实况格式", "實況格式", "写真形式");
static const Z8UiText mute = LABEL4("Shutter Mute", "快门静音", "快門靜音", "シャッター静音");
static const Z8UiText key = LABEL4("Playback Key", "回放按键", "重播按鍵", "再生ボタン");
static const Z8UiText folder = LABEL4("Live Folder", "实况存储位置", "實況儲存位置", "保存先フォルダ");
static const Z8UiText export_log = LABEL4("Export Live Log", "导出实况诊断日志", "匯出實況記錄檔", "ログを出力");
static const Z8UiText stats = LABEL4("Stats", "统计", "統計", "回数");
static const Z8UiText apple   = LABEL4("Apple Live Photo", "Apple Live Photo", "Apple Live Photo", "Apple Live Photo");
static const Z8UiText android = LABEL4("Android Motion Photo", "Android Motion Photo", "Android Motion Photo", "Android Motion Photo");
static const Z8UiText dual    = LABEL4("Dual output", "双格式输出", "雙格式輸出", "両形式で保存");

Z8UI_HELP(h_live, "Record a short video clip\nalongside each photo (Live\nPhoto). Configure format,\nmute, playback key, folder,\nand diagnostics inside.", "拍照时同步记录一段实况短\n视频（Live Photo）。\n进入后可设置格式、静音、\n回放按键、保存目录与日志。", "拍照時同步記錄一段實況短\n片（Live Photo）。\n進入後可設定格式、靜音、\n重播按鍵、儲存目錄與日誌。", "静止画と同時に短い動画（ラ\nイブフォト）を記録します。\n形式、静音、再生ボタン、保\n存先、ログを確認できます。");
Z8UI_HELP(h_lp_fmt, "Choose Live Photo export\nformat: Apple Live Photo\n(JPG+MOV), Android Motion\nPhoto (single JPG), or Dual\noutput (both).", "选择实况照片导出格式：\nApple（JPG+MOV）、\nAndroid 动态照片（单 JPG\n内嵌视频）或双格式同时\n输出。", "選擇實況照片匯出格式：\nApple（JPG+MOV）、\nAndroid 動態照片（單 JPG\n內嵌影片）或雙格式同時\n輸出。", "ライブ写真の保存形式を選び\nます：Apple（JPG+MOV）、\nAndroid モーションフォト\n（単一 JPG）、または両形式\nで保存。");
Z8UI_HELP(h_mute, "Silence the simulated shutter\nsound while recording Live\nPhoto clips so the clip audio\nstays clean.", "实况拍照时自动关闭电子快\n门提示音，避免快门声录进\n实况视频里。", "實況拍照時自動關閉電子快\n門提示音，避免快門聲錄進\n實況影片裡。", "ライブフォト撮影時のシャッ\nター音を消し、動画への混入\nを防ぎます。");
Z8UI_HELP(h_key, "Allow pressing the REC button\nduring photo playback to play\nthe attached Live Photo video\nclip.", "开启后，在回放照片界面按\n机顶红色 REC 键即可直接\n播放关联的实况短视频。", "開啟後，在重播照片介面按\n機頂紅色 REC 鍵即可直接\n播放關聯的實況短片。", "写真再生中に REC ボタンを\n押すと、関連するライブ動画\nを再生します。");
Z8UI_HELP(h_store, "Choose whether Live Photo\nclips are stored in the main\ncard DCIM folder or the\nlegacy LIVE folder.", "选择实况视频的保存位置：\n主卡照片目录（推荐，方便\n随照片一起管理）或旧版\nLIVE 目录。", "選擇實況影片的儲存位置：\n主卡照片目錄（建議，方便\n隨照片一起管理）或舊版\nLIVE 目錄。", "ライブ動画の保存先をメイン\nフォルダー（推奨）または旧\nLIVE フォルダーから選びま\nす。");
Z8UI_HELP(h_log, "Flush the in-memory Live\nPhoto diagnostic ring buffer\nto a log file on the card for\ntroubleshooting.", "将内存中的实况拍摄诊断日\n志立刻写入存储卡，用于排\n查录音、保存或回放异常。", "將記憶體中的實況拍攝診斷\n日誌立刻寫入記憶卡，用於\n排查錄音、儲存或重播異常。", "メモリ内のライブフォト診断\nログをカードへ書き出します。\n不具合調査用です。");
Z8UI_HELP(h_lstat, "Read-only counters showing\ncompleted Live Photo\nrecordings, playback\nlaunches, and any dropped\nclips.", "只读状态项：显示本次开机\n以来实况视频的录制成功次\n数、回放次数及异常统计。", "唯讀狀態項：顯示本次開機\n以來實況影片的錄製成功次\n數、重播次數及異常統計。", "ライブ動画の記録回数、再生\n回数、エラー件数を表示しま\nす（表示専用）。");

static const Z8UiOption formats[] = {
    { EXT_LP_FMT_APPLE, LABEL4("Apple Live Photo", "Apple Live Photo", "Apple Live Photo", "Apple Live Photo") },
    { EXT_LP_FMT_ANDROID, LABEL4("Android Motion Photo", "Android Motion Photo", "Android Motion Photo", "Android Motion Photo") },
    { EXT_LP_FMT_DUAL, LABEL4("Dual output", "双格式输出", "雙格式輸出", "両形式で保存") },
};
static const Z8UiOption keys[] = {
    { 0u, LABEL4("Off", "关闭", "關閉", "OFF") },
    { 9u, LABEL4("REC", "REC", "REC", "REC") },
};
static const Z8UiOption folders[] = {
    { 0u, LABEL4("Primary 100LIVE_", "主卡 100LIVE_", "主卡 100LIVE_", "主カード 100LIVE_") },
    { 2u, LABEL4("Legacy LIVE\\", "兼容 LIVE\\", "相容 LIVE\\", "従来 LIVE\\") },
};

static void apply(ExtSnapshot *s)         { ext_cfg_apply_live(s->live_req, s->live_mute, s->live_pb_key); }
static void apply_folder(ExtSnapshot *s)  { ext_cfg_apply_live_storage(s->live_storage); }
static void apply_format(ExtSnapshot *s)  { ext_cfg_apply_live_format(s->live_format); }
static void run_export(ExtSnapshot *s)    { (void)s; ext_cfg_request_action(Z8_NF_ACT_FLUSH_LP_LOG); }

static void show_stats(const ExtSnapshot *s, Z8UiLine *l) {
    static const char phases[][4] = { "OFF", "PRP", "WRM", "RDY", "BSY", "ERR", "CRD", "?" };
    z8ui_put_ascii(l, phases[s->live_phase < 7u ? s->live_phase : 7u]);
    z8ui_put_ascii(l, " TX "); z8ui_put_u32(l, s->live_tx);
    if (s->live_tx_err) { z8ui_put_ascii(l, " E"); z8ui_put_u32(l, s->live_tx_err); }
    z8ui_put_ascii(l, " ENC "); z8ui_put_u32(l, s->live_encoded);
    z8ui_put_ascii(l, " PB "); z8ui_put_u32(l, s->live_pb_frames);
}

static const Z8UiRow rows[] = {
    Z8UI_BACK,
    Z8UI_TOGGLE(capture, h_live, live_req, apply),
    Z8UI_LINK(format, h_lp_fmt, LIVE_FORMAT, Z8UI_FIELD(live_format), Z8UI_OPTIONS(formats)),
    Z8UI_TOGGLE(mute, h_mute, live_mute, apply),
    Z8UI_CHOICE(key, h_key, live_pb_key, apply, keys),
    Z8UI_CHOICE(folder, h_store, live_storage, apply_folder, folders),
    Z8UI_ACTION(export_log, h_log, run_export),
    Z8UI_INFO(stats, h_lstat, .value = show_stats),
};
Z8UI_DEFINE_PAGE(live, ROOT, rows);

static const Z8UiRow format_rows[] = {
    Z8UI_BACK,
    Z8UI_PICK(apple, h_lp_fmt, live_format, apply_format, EXT_LP_FMT_APPLE),
    Z8UI_PICK(android, h_lp_fmt, live_format, apply_format, EXT_LP_FMT_ANDROID),
    Z8UI_PICK(dual, h_lp_fmt, live_format, apply_format, EXT_LP_FMT_DUAL),
};
Z8UI_DEFINE_PAGE(live_format, LIVE, format_rows);
