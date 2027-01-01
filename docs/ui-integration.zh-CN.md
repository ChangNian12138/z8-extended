# 接入 z8-ui

[English](ui-integration.md) · **简体中文** · [框架与插件](https://github.com/YCX81/z8-ui) · [直绘接口](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.zh-CN.md) · [Issue #11](https://github.com/YCX81/z8-extended/issues/11)

[ui 子模块](../ui)记录已测试的 z8-ui 提交。默认固件构建和原厂行表预览仍可独立使用。开发 UI 或运行完整主机测试时需要初始化子模块。

默认固件沿用原厂的 15 行控制器。主机快照使用七个示例模块，依次打开选项、模块页和「更多扩展」。测试另覆盖 0、5、6、7、20 个模块以及两种安全模式。选项页每次先打开父菜单。插件选择器每页容纳 12 项，分别保存背屏和取景器选择。`--ui-direct-paint` 编译直绘入口，插件管理、卡包加载和 LVGL 仍需单独适配。

## 复现固定版本

```sh
git submodule update --init -- ui
git submodule status -- ui
bash tests/ui/paint.sh
bash tests/ui/menu.sh check
```

已有仓库切到该分支或拉取新版本后，执行 `git submodule update --init -- ui`。[路径检查](../tools/ui_paths.sh)会核对固定提交和已跟踪文件的本地改动。构建过程不联网，子模块缺失或版本不符时提前报错。若已安装 Clang、ld.lld 和 llvm-nm，还可用 `bash tests/ui/target.sh` 进行 AArch64 裸机目标部分链接。无需原厂固件，不产生更新包。

## 双仓联调

假设两个仓库放在同一父目录下，在固件仓根目录运行以下命令。

```sh
export Z8_UI_ROOT="$(cd ../z8-ui && pwd)"
bash tests/ui/paint.sh
bash tests/ui/menu.sh check
unset Z8_UI_ROOT
```

环境变量只选择本次测试的源码，不修改固定提交。升级时先在 z8-ui 测试并推送，再到固件仓的 `ui` 子目录检出相应提交。回固件根目录执行 `git add ui`，取消环境变量并重新跑主机测试，将子模块指针和适配变更一起提交。

## 代码边界

- z8-ui 提供 `sdk/`、`runtime/`、`plugins/`、打包和预览工具。编译时加入 `sdk` 头文件目录，运行时源码只编译一次。[目标链接检查](../tests/ui/target.sh)列出独立于菜单表的源码。
- z8-extended 保留[原厂行表](ui-framework.zh-CN.md)、[菜单桥接](../core/ui/z8_present_menu.c)、[场景桥接](../core/ui/z8_present_scene.c)、[只读主体适配](../modules/ai-af/ui/z8_focus_subject.c)、原厂输入及存储访问。[菜单测试](../tests/ui/menu.sh)覆盖 `Z8_UI_PLUGIN_MANAGER` 管理页与真实行表。
- [原厂呈现器](../core/ui/z8_present_native.c)读取硬件时钟，给 SDK 绑定类型化的 VG 函数。[显示驱动](../core/display/native_display.c)管理原厂地址、画布、锁、状态恢复和提交。启用直绘时所有相关编译单元统一设置 `Z8_UI_DIRECT_PAINT=1`。[直绘测试](../tests/ui/paint.sh)将新仓的标记示例链接到模拟页面，覆盖两种构建配置。
- 页面所属任务负责在导航后请求重绘，成功释放前必须保留后端和上下文。默认固件没有启用卡包加载或 LVGL。

## 编译直绘路径

在常规 `build.py` 参数中加上 `--ui-direct-paint`，为显示驱动、动态照片、扩展菜单和回放统一启用直绘。构建器保留两个直绘入口，供载荷链接，并将开关写入 `manifest.json`。开发时可用 `--main-only`。单独编译的后端需使用相同开关和配套 SDK。

两种模式的内嵌显示对象均为 6,072 字节。开启直绘后，绘制状态占用原来一个矩形的 32 字节，场景批次容量从 128 调整为 127，动态照片和回放字段的偏移保持不变。用 Clang 运行 `bash tests/ui/abi.sh` 可编译并逐字节比较两对 AArch64 对象。

独立的只读 OpenVG 函数表在 `vgSetPixels` 后追加[新入口](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.zh-CN.md#裁剪矩形与子图)。链接器给出表后的代码起点。函数表与宿主须配套构建。驱动借用直绘时闲置的路径缓冲区保存最多 32 个裁剪矩形，先恢复列表，再恢复启用状态。

完成构建后，使用 Clang、ld.lld 和 llvm-nm 运行 `bash tests/ui/target.sh path/to/output`。该命令还会仅用 `stage1/payload.ld` 实际导出的符号链接标记示例、呈现器和场景回退路径。即使常规部分链接成功，缺失的驱动符号也会在这一步报错。

## 已知遗留问题

### 已注册人脸列表停留在 0x5D5 设置菜单内

当前在 0x5D5 的人脸优先子菜单中选择“已注册人脸”后，菜单会主动退出到取景界面，再在取景画面上方显示 600x380 的 2x4 头像网格。后续目标如下：

- 在 0x5D5 设置菜单内部直接显示 2x4 头像网格和样本检视墙，不提前跳回取景界面。
- 界面高度占满 480 px，横向区域与其它 0x5D5 设置页一致（x=76，w=644），左侧继续保留原厂菜单分类图标栏。
- 只有当用户明确选择“拍摄照片注册”或“相册注册”时，才退出设置菜单并切往取景界面或回放界面。

该项改动需要同步调整 `modules/face-priority/ui/` 下的按键接管逻辑（`z8_ai_bluebox.c`、`z8_p0_ux_bridge.c` 和 `p0_face_grid.c`），在菜单宿主模式和取景快捷键（f2）模式之间清晰区分输入来源，并在 0x5D5 菜单中接入上下左右、OK、DISP、删除键和 MENU 事件。当前阶段先保持取景叠加层路径稳定，将此项留待人脸模块联动阶段专项处理。

### 人脸场景完整视觉与四语/竖拍人工验收（阶段 B）

当前已在空卡环境下完成 0x5D5 菜单、2x4 头像网格空槽、来源选择弹窗与透明取景引导框的自动化和人工初验。下列覆盖项留作后续人工验收：

- 挂载含已注册样本的虚拟卡，核验 2x4 网格有图态、快捷操作栏、删除确认弹窗与 600x380 样本检视墙（64x64 缩略图与 128x128 放大图）的字号、对齐与对比度。
- 实测实拍注册与相册注册确认弹窗（含特征提取、确认、保存成功与错误提示状态）以及 384x96 多角度注册引导卡的显示效果。
- 逐一核验简体中文、繁体中文、英文与日文四种语言的排版，以及竖拍 90/270 度旋转显示。
