# 存储卡 UI 包

[菜单设置](ui-plugins.zh-CN.md) · [Slate 源文件](../plugins/slate/slate.json) · [打包工具](../tools/ui_pack.py) · [宿主接口](../core/ui/z8_ui_pack.h)

## 安装、更新和卸载

这是一项供宿主接入的实验接口。需要先有支持 ZUIP v1 的宿主。默认正式构建未启用，原厂固件和只有静态注册表的旧构建不会读取这些文件。首次接入需要构建宿主，之后更换兼容的包只需更换文件。

1. 把单个 `UI04.ZUI` 或多份包复制到扩展使用的卡目录，例如 `FWEXT/UI04.ZUI`。解压后保持一层目录，保留原有文件。不要改包的文件名或覆盖 `UISET0.CFG`、`UISET1.CFG`。
2. 冷启动后，在「扩展设置 → UI 插件管理 → 背屏 / 取景器 EVF → 选择界面」用 OK 选择，再返回保存。两屏可以使用相同或不同的界面。扩展菜单行与十字框仍由各自开关管理。
3. 更新时替换同一编号的文件。卸载时只移走该包，再冷启动。若某屏选中的包缺失或失效，该屏使用原厂绘制，其他包和另一块屏保留。重新放回原编号可恢复选择。要永久取消，选「原厂」并保存。
4. 编号是持久身份。01 和 04–32 可用，02 和 03 留给行与取景叠层。两个包重号时请作者更换新包的编号并重新打包。旧编号被复用会继承原选择。不要在使用过程中热换卡或覆盖文件。

## 制作一份界面

只需 Python 3 标准库。将下列内容保存为 `mine.json`。示例仅接管对焦模式页，三项从下方上推。默认保留原厂拨轮，按 OK 使用当前项，点按使用命中项，左键请求返回。

```json
{
  "id": 5, "name": "Blue", "duration_ms": 180, "easing": "out_quad",
  "pages": {
    "focus": {
      "events": {"ok": "activate", "tap": "activate", "left": "back"},
      "layers": [
        {"op": "fill", "box": [0, 0, 720, 480], "color": "#102640"},
        {"op": "text", "box": [32, 15, 640, 44], "key": "title", "size": 32, "color": "#FFFFFF"},
        {"source": "rows", "op": "fill", "when": ["selected"], "box": [20, 72, 680, 96], "step": [0, 120], "from": [0, 36], "size": 12, "color": "#265DA0"},
        {"source": "rows", "op": "text", "box": [40, 94, 600, 52], "step": [0, 120], "from": [0, 36], "key": "label", "size": 32, "color": "#FFFFFF"},
        {"source": "rows", "op": "hit", "when": ["!disabled"], "box": [20, 72, 680, 96], "step": [0, 120], "from": [0, 36], "key": "item"}
      ]
    }
  }
}
```

```sh
python3 tools/ui_pack.py mine.json dist/FWEXT
python3 tools/ui_pack.py plugins/slate/slate.json dist/FWEXT
bash tests/ui/menu.sh check
```

第一条生成 `UI05.ZUI`，第二条生成 `UI04.ZUI`。分发时只需要对应的 ZUI 文件。宿主提供字体、图标和动态文本，包内没有任意程序、外部库或地址。CRC32 检测传输错误，不证明作者身份。

## 页面、图层和事件

每个包至少实现 `photo` 或 `focus` 之一。宿主须把实际页号映射为这两种视图。当前画布为 720 × 480，照片菜单最多七行可见，对焦模式固定三行。示例的界面名称最多 18 个字符，建议使用简短英文以便不同字体显示。

| 字段 | 含义 |
| --- | --- |
| `source` | 默认 `once`。可选 `rows`、`parents`、`tab0` 至 `tab6`。相邻同源层按行成组重复。子页缺少所需父页快照时回退。 |
| `op`、`key` | `fill` 绘制矩形。文本 `text` 可配 `label value title position tab_name`。图标 `icon` 可配 `icon tab_icon back arrow tick`。命中区 `hit` 配 `item return tab`，最上层优先。 |
| `box`、`step` | 终点矩形 [x, y, 宽, 高]。每行偏移 [dx, dy]。所有端点及重复项必须在画布内。 |
| `from`、`track` | 起点相对终点偏移 [dx, dy]。命中区单独指定相同偏移。`once` 可用 `track` 按光标比例增加横坐标和宽度。 |
| `size`、`align`、`color` | 圆角半径、字号或图标尺寸。字号 8–64，资源须受宿主支持。文本对齐为 `left center right` 之一，颜色用 #RRGGBB。 |
| `when` | 条件同时成立才绘制。`selected disabled checked link value icon` 可加 ! 取反。当前光标与已确认项分别为 `selected` 和 `checked`。 |
| `duration_ms`、`easing` | 0–2000 毫秒，曲线支持 `linear out_quad out_cubic`。宿主调用转场后生效，当前试验宿主仅在子页进入时启动。 |

`events` 把 `up down left right ok cancel dial press drag release abort tap` 映射到 `default consume activate back previous next move scroll prev_tab next_tab`。未声明的键盘事件沿用默认动作。自绘页面的指针手势由框架捕获，点击默认激活命中项。禁用项、过期页面和旧屏幕的事件沿用框架校验。自定义响应是动作请求，实际可用范围取决于宿主转发的事件和支持的动作，不能通过 UI 包直接控制硬件。

## 宿主实现

- 启用原生管理页并链接 `z8_ui_pack.c`。在存储线程准备新的一组 `ZuPack` 和 `ZpRegistration`，调用 `zu_scan`。回调按编号读文件，最多读取 4177 字节，保留最后一字节用于拒绝过长文件。返回实际长度，缺失或出错返回 0。不要在 GUI 绘制线程读卡。
- 表的前 N 项是成功加载的包，追加静态行和叠层后调用 `zp_registry_init`。向 GUI 一次性发布完成的表。运行期间存储地址和内容保持不变，不覆盖正在使用的包。30 个包需约 126 KiB，建议按宿主预算显式预留，避免放在小栈上。
- 保存使用原有双槽。以 `zp_store_mask` 和注册表可用位的交集更新每块屏。先检查安全旁路，再查页。匹配到包时由 `zu_open` 打开，传入可写的行数组并额外留八项，`ZuModel` 与行数组的生命期覆盖当前会话。先合成和检查所有资源，再提交到原生渲染器。未支持的资源或超限回退原厂。
- v1 最多 128 层，每帧上限 160 条绘制命令及 24 个命中区。80 字节头包含版本、ID、曲线、页掩码、时长、层数、CRC32、UTF-16LE 名称和两个事件表。每层 32 字节。所有多字节字段按小端读取，CRC32 覆盖整包，计算时将自身四字节置零。格式与运行时校验分别见打包工具及 [C 读包器](../core/ui/z8_ui_pack.c)。
- 主机回归比较原版 Slate 的绘制命令、命中区和事件，另起进程验证更换包和配置选择。它不覆盖相机的介质驱动、实体按键或显示时序。
