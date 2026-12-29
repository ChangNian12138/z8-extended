# 接入 z8-ui

[English](ui-integration.md) · **简体中文** · [框架与插件](https://github.com/YCX81/z8-ui) · [直绘接口](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.zh-CN.md) · [Issue #11](https://github.com/YCX81/z8-extended/issues/11)

[ui 子模块](../ui)记录已测试的 z8-ui 提交。默认固件构建和原厂行表预览仍可独立使用。开发 UI 或运行完整主机测试时需要初始化子模块。

## 复现固定版本

```sh
git clone -b feat/ui-framework --recurse-submodules https://github.com/YCX81/z8-extended.git
cd z8-extended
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
