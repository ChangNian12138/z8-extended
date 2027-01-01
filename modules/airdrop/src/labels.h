/* SPDX-License-Identifier: GPL-3.0-only */
/* Playback draws directly on the photo, independently of the setup menu's text IDs. */
/* One text size, like the stock dialogs: a line holds 24 half-width cells. */
enum AdLabel {
    AD_SELECT, AD_START, AD_SEARCH, AD_VISIBLE, AD_WAIT, AD_SEND, AD_CONFIRM,
    AD_CANCEL, AD_BACK, AD_CLOSE, AD_SENT, AD_TIMEOUT, AD_DECLINED, AD_CANCELLED,
    AD_NO_LINK, AD_CARD, AD_FAILED, AD_UNAVAILABLE, AD_PAYLOAD, AD_WIFI, AD_FINISH,
    AD_SELECT_DEVICE, AD_CHANGED, AD_BUSY, AD_CONFIRM_LIVE, AD_CONFIRM_BURST,
    AD_PREPARING, AD_COMPOSING, AD_CONNECTING, AD_REQUESTING, AD_SENDING, AD_RECEIPT
};

static const char *const ad_labels[][4] = {
    [AD_SELECT]      = {"Select", "选择", "選擇", "選択"},
    [AD_START]       = {"Starting AirDrop…", "正在启动 AirDrop…", "正在啟動 AirDrop…", "AirDrop を起動中…"},
    [AD_SEARCH]      = {"Searching for devices…", "正在搜索设备…", "正在搜尋裝置…", "機器を検索中…"},
    [AD_VISIBLE]     = {"Allow AirDrop on Mac.", "请确认 Mac 允许隔空投送", "請確認 Mac 允許隔空投送", "Mac の受信設定を確認"},
    [AD_WAIT]        = {"Waiting for a response…", "等待对方接受…", "等待對方接受…", "応答を待っています…"},
    [AD_PREPARING]   = {"Preparing to send…", "正在准备发送…", "正在準備傳送…", "送信を準備中…"},
    [AD_COMPOSING]   = {"Creating Live Photo…", "正在合成实况照片…", "正在製作原況照片…", "Live Photo を作成中…"},
    [AD_CONNECTING]  = {"Connecting…", "正在连接…", "正在連線…", "接続中…"},
    [AD_REQUESTING]  = {"Sending request…", "正在发送请求…", "正在傳送要求…", "リクエストを送信中…"},
    [AD_SENDING]     = {"Sending…", "正在发送…", "正在傳送…", "送信中…"},
    [AD_RECEIPT]     = {"Waiting for receipt…", "等待传输确认…", "等待傳送確認…", "受信確認を待っています…"},
    [AD_SEND]        = {"Send", "发送", "傳送", "送信"},
    [AD_CONFIRM_LIVE] = {"Send Live Photo to:", "将 Live Photo 发送至：", "將 Live Photo 傳送至：", "Live Photo の送信先："},
    [AD_CONFIRM_BURST] = {"Send burst as Live to:", "将连拍作为 Live 发送至：", "將連拍作為 Live 傳送至：", "連写を Live で送信："},
    [AD_CONFIRM]     = {"Send photo to:", "将照片发送至：", "將相片傳送至：", "画像の送信先："},
    [AD_CANCEL]      = {"Cancel", "取消", "取消", "キャンセル"},
    [AD_BACK]        = {"Back", "返回", "返回", "戻る"},
    [AD_CLOSE]       = {"Close", "关闭", "關閉", "閉じる"},
    [AD_SENT]        = {"Photo sent.", "照片已发送", "相片已傳送", "送信しました"},
    [AD_TIMEOUT]     = {"No response.", "无响应", "無回應", "応答がありません"},
    [AD_DECLINED]    = {"Transfer declined.", "对方已拒绝", "對方已拒絕", "受信が拒否されました"},
    [AD_CANCELLED]   = {"Transfer canceled.", "发送已取消", "傳送已取消", "送信をキャンセルしました"},
    [AD_NO_LINK]     = {"Connection lost.", "连接已断开", "連線已中斷", "接続が切れました"},
    [AD_CARD]        = {"Check the memory card.", "请检查存储卡", "請檢查記憶卡", "カードを確認してください"},
    [AD_FAILED]      = {"Unable to send photo.", "无法发送照片", "無法傳送相片", "送信できません"},
    [AD_UNAVAILABLE] = {"AirDrop unavailable.", "无法使用 AirDrop", "無法使用 AirDrop", "AirDrop を使用できません"},
    [AD_PAYLOAD]     = {"Check file on card.", "请检查存储卡上的文件", "請檢查記憶卡上的檔案", "カードのファイルを確認"},
    [AD_WIFI]        = {"Wi-Fi unavailable.", "无法使用 Wi-Fi", "無法使用 Wi-Fi", "Wi-Fi を使用できません"},
    [AD_FINISH]      = {"Disconnecting…", "正在断开连接…", "正在中斷連線…", "接続を終了中…"},
    [AD_SELECT_DEVICE] = {"Select AirDrop device", "选择 AirDrop 设备", "選擇 AirDrop 裝置", "AirDrop 機器を選択"},
    [AD_CHANGED]     = {"Select the device again.", "请重新选择设备", "請重新選擇裝置", "機器を選び直してください"},
    [AD_BUSY]        = {"Busy", "请稍候", "請稍候", "処理中"},
};
