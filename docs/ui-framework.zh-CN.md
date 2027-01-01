# 菜单框架

[English](ui-framework.md) | **简体中文**

[子模块版本与双仓联调](ui-integration.zh-CN.md) · 接入 LVGL 或自定义 OpenVG 效果时，参见[直绘后端和刷新调度](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.zh-CN.md)。

这是修改 `设置 → Z8 扩展设置` 菜单的统一标准。一个页面就是一张行表：你只写这张表，以及模块特有的小函数；行数、绘制、置灰、隐藏、`?` 说明、`OK` / `LEFT` 按键和光标都由框架处理。

不需要改 `ext_menu_ui.c`，也不需要碰原生页号、文本 ID、ROM 地址或链接脚本。

| 文件 | 用途 |
| :--- | :--- |
| [`core/ui/pages.def`](../core/ui/pages.def) | 唯一的页面清单：ID、编号、源文件 |
| [`core/ui/z8_ui.h`](../core/ui/z8_ui.h) | 页面可以使用的全部接口 |
| `core/ui/root_page.c`、`modules/<name>/ui/*_page.c` | 各个页面 |
| [`tests/ui/menu.sh`](../tests/ui/menu.sh) | 在电脑上预览和检查，不需要相机，也不需要固件文件 |

照着写时，[`lut_page.c`](../modules/lut-3d/ui/lut_page.c) 最简单。

## 加一行

前提是这个设置已经存在：`ExtSnapshot` 里有字段，并且有负责生效和保存的 `ext_cfg_apply_*` 函数（没有的话见[下文](#新增一个还不存在的设置)）。然后在模块的页面文件里写：

```c
static const Z8UiText mute = LABEL4("Mute Sound", "静音", "靜音", "音声オフ");
Z8UI_HELP(h_mute, "Record clips without\nsound.", "录制时不带声音。", "錄製時不帶聲音。", "音声なしで記録します。");

static void apply(ExtSnapshot *s) { ext_cfg_apply_live(s->live_req, s->live_mute, s->live_pb_key); }

    /* 放进 rows[] */
    Z8UI_TOGGLE(mute, h_mute, live_mute, apply),
```

按 `OK` 时，框架先把新值写进一份私有的设置副本，再把副本交给你。需要联动的字段在副本里改好，然后调用自己的 `ext_cfg_apply_*`。

| 行 | 按 `OK` | 显示 |
| :--- | :--- | :--- |
| `Z8UI_BACK` | 离开本页 | `< 返回上一级` |
| `Z8UI_TOGGLE(label, help, field, apply)` | 0 ↔ 1 | `开启` / `关闭` |
| `Z8UI_CHOICE(label, help, field, apply, options)` | 切到下一个选项 | 选项文字 |
| `Z8UI_NUMBER(label, help, field, apply, min, max)` | 加 1，超过 `max` 回到 `min` | 数字 |
| `Z8UI_PICK(label, help, field, apply, value)` | 存入 `value` 并离开本页 | 当前项前面有 `*` |
| `Z8UI_LINK(label, help, PAGE)` | 打开该页 | 标签 |
| `Z8UI_ACTION(label, help, run)` | 调用 `run` | 标签 |
| `Z8UI_INFO(label, help)` | 无动作 | 标签 |

任何一行末尾都可以追加：

- `.state = fn`：返回 `Z8UI_SHOW`、`Z8UI_GREY`（可见，但 `OK` 无效）或 `Z8UI_HIDE`（下面的行上移）。
- `.value = fn`：用 `z8ui_put*` 写出 `标签: ` 后面的内容。
- `Z8UI_FIELD(field)`：让 `LINK`、`ACTION`、`INFO` 行把字段显示为 `开启` / `关闭`；要显示别的文字就再加 `Z8UI_OPTIONS(options)`。

每次绘制页面都会调用 `.state` 和 `.value`，它们只能读取传入的快照。

## 加一页

1. 新建 `modules/<name>/ui/<something>_page.c`。必须以 `_page.c` 结尾，测试和链接脚本按这个名字识别。

   ```c
   /* SPDX-License-Identifier: GPL-3.0-only
    * Setup -> Z8 Extensions -> Example. */
   #include "z8_ui.h"

   static const Z8UiText used = LABEL4("Slots Used", "已用槽位", "已用槽位", "使用中");
   Z8UI_HELP(h_used, "Number of Picture Control\nslots in use.", "已使用的槽位数量。", "已使用的槽位數量。", "使用中のスロット数です。");

   static void show_used(const ExtSnapshot *s, Z8UiLine *l) { z8ui_put_u32(l, s->c64_used_slots); }

   static const Z8UiRow rows[] = {
       Z8UI_BACK,
       Z8UI_INFO(used, h_used, .value = show_used),
   };
   Z8UI_DEFINE_PAGE(example, ROOT, rows);   /* 名称、上级页面、行表 */
   ```

2. 在 `core/ui/pages.def` 里加一行，编号取下一个空号：

   ```c
   Z8UI_PAGE(EXAMPLE, 15, example, "modules/<name>/ui/example_page.c")
   ```

3. 在上级页面（这里是 `core/ui/root_page.c`）加一行 `Z8UI_LINK(label, help, EXAMPLE, .state = when_awake)`。

构建、测试和字形检查都通过 `pages.def` 找到这个文件。页面在所有构建配置里都会链接；如果模块可以关闭，它的空桩要像 `modules/lut-3d/stub/` 那样，保证 `ext_cfg_apply_*` 仍然可用。

## 预览与检查

```bash
tests/ui/menu.sh show EXAMPLE
tests/ui/menu.sh check
tests/ui/menu.sh update
```

- `show`：用四种语言打印一页，包括 `?` 说明。置灰的行在文字前有 `-`。
- `check`：已接入 `tests/run_host_c_tests.sh` 和 CI。它测试行引擎；检查每张表（某种语言漏写、设置没有 `apply`、值放不进字段、没有返回行等）；用随机设置打开所有页面；最后把每页的显示内容和每次 `OK` 的结果与 `tests/ui/menu_snapshot.txt` 比较。
- `update`：把当前菜单存为新快照。快照要和改动一起提交，审阅者看它的 diff 就知道用户会看到什么变化。快照发生合并冲突时，重新运行 `update` 即可，不要手工合并。

模拟器运行的是真实菜单代码，但不绘制像素，所以判断不了文字是否超出屏幕宽度。这一点要靠 QEMU 或相机确认。

## 规则

- **四种语言**都要写，统一用 `LABEL4` 和 `Z8UI_HELP`，并且只用普通字符串字面量。其他地方不能出现非 ASCII 文字。
- **行文字**超过 62 个字符会被截断。屏幕上能看到的更短，长度请参考现有的行。
- **`?` 说明**用 `\n` 自己换行。现有文字最多 32 列、12 行（中文最多 28 列；一个汉字或假名算两列）。
- **字形**：相机只能显示字库里有的字。带中日韩字体构建时，如果新增文字不在字库里，构建会失败并列出缺的字。
- **每页最多 14 个可见行**。可能超过时 `check` 会失败，请拆成两页。
- **不能有可写全局变量，不能用浮点**。固件代码没有 `.data` 和 `.bss`。
- **不能阻塞**。回调运行在 GUI 线程；读写卡或编解码要用 `ext_cfg_request_action` 发起。
- **字段**只能是 1 或 4 字节，也就是 `uint8_t` 或 `uint32_t`。
- **页面编号**连续且永不复用。两个分支用了同一个编号时，后合并的一方改用下一个。
- **空间**：一行占 56 字节，文字另算。出现 `ld.lld: ... bank exhausted` 说明 ROM 区满了，先精简文字；要在 ROM 区之间搬东西，请先[提 Issue](../CONTRIBUTING.zh-CN.md)。

## 新增一个还不存在的设置

框架不负责保存设置。请在 `core/runtime/ext_menu/` 里参照 `portrait_on`：

1. 在 `ext_menu.h` 的 `ExtSnapshot` 里加字段，并在 `ext_cfg_snapshot()` 里填值。
2. 声明并实现 `ext_cfg_apply_<name>()`：让值生效并排队保存。在 `ext_cfg.c` 里，和同一条配置记录的其他字段一起完成读取、校验和默认值。
3. 在 `tests/ui/menu_sim.c` 里加一个同名函数，打印收到的参数；并在 `settings_default()` 和 `settings_random()` 里给字段赋值。

## 不在框架范围内

| 界面 | 所在位置 |
| :--- | :--- |
| `pages.def` 中标为 `Z8UI_LEGACY` 的扩展页（C64、诊断、S&Q、人脸优先、AF） | `ext_menu_ui.c`。修 bug 直接改那里；要加较多内容，先把页面迁到行表 |
| LUT 浏览页（`0x5D6`）、S&Q 页（`0x551`）及其原生行 | `lut-3d` 与 `sq-video` 的生成脚本 |
| 自定义按键 `f2` / `g1` / `g2` 和 `i` 菜单 | `modules/face-priority/ui`、`modules/sq-video` |
| 取景画面上的叠加显示 | 由绘制它的模块负责 |

### 把旧页面迁到行表

1. 按原来的文字和顺序写好页面文件，把 `pages.def` 中对应行的 `Z8UI_LEGACY` 改成 `Z8UI_PAGE`，编号不变。
2. 删除 `ext_menu_ui.c` 里对应的分支，以及 `ext_help.h`、`ext_help.inc` 里的条目。
3. 运行 `tests/ui/menu.sh check`，不要先运行 `update`。没有差异就说明用户看到的菜单没有变化。
