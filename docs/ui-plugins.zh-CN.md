# 按范围接入 UI 插件

[整体设计](ui-design.zh-CN.md) · [整页呈现](ui-presentation.zh-CN.md) · [显示和输入](ui-output.zh-CN.md) · [取景叠层](ui-focus.zh-CN.md)

这些接口供静态链接。正式构建默认沿用原厂绘制。接入前要确定每个控件的输入归属和回退单位。

| 改动范围 | 接口 | 由谁处理输入 | 回退单位 |
| --- | --- | --- | --- |
| 扩展菜单的单行 | [`zp_extensions_row`](../plugins/extensions/z8_extensions.h) | 原有菜单控制器和原厂控件 | 当前行 |
| 整页、浮窗、控件布局和转场 | [`ZpPlugin`](../core/ui/z8_present.h) | 宿主选择事件入口，插件可处理按键、拨轮和手势 | 页面会话 |
| 取景框和十字 | [`ZfPlugin`](../core/overlays/z8_focus.h) 和 [`zf_crosshair`](../plugins/crosshair/z8_crosshair.h) | 取景服务保留选择、跟踪和测距 | 单个目标，绘制错误时整批 |

## 统一注册与双屏开关

[注册表](../core/ui/z8_registry.h) 只保存宿主提供的静态表指针和两路开关，不分配内存。插件编号固定在 1 到 32 之间，每个编号占掩码中的一位。表和回调至少要存活到最后一个事件处理完毕。无卡、扩展休眠或安全旁路时，宿主直接使用原厂入口，跳过注册和匹配。

例子中 `photo_plugin` 由宿主提供。背屏开启三个插件，EVF 仅开启扩展行和取景十字。两路使用同一份插件代码。状态、输出和缓冲区分别由宿主保存。

```c
#include "z8_registry.h"
#include "z8_extensions.h"
#include "z8_crosshair.h"

extern const ZpPlugin photo_plugin;
enum { PHOTO_UI = 1, EXT_ROWS = 2, CROSSHAIR = 3 };

static int photo_page(uint16_t page) {
    return page == 0x19 || page == 0x88;
}

static const ZpRegistration table[] = {
    {.id=PHOTO_UI, .scope=ZP_PAGE, .match=photo_page, .plugin=&photo_plugin},
    {.id=EXT_ROWS, .scope=ZP_ROW, .page=0x05D5, .plugin=&zp_extensions_row},
    {.id=CROSSHAIR, .scope=ZP_OVERLAY, .overlay=&zf_crosshair}
};

int configure_ui(ZpRegistry *registry) {
    uint32_t shared = ZP_BIT(EXT_ROWS) | ZP_BIT(CROSSHAIR);
    return zp_registry_init(registry, table, sizeof table / sizeof table[0]) &&
           zp_registry_set(registry, ZP_LCD, shared | ZP_BIT(PHOTO_UI)) &&
           zp_registry_set(registry, ZP_EVF, shared);
}
```

- 初始化成功后两路默认全关。重复编号、错误 ABI、单行插件声明事件回调等会使整表初始化失败。宿主保持原厂界面。`zp_registry_set` 替换指定输出的完整掩码。写入 0 关闭该屏全部插件，未注册的位会使本次更新失败并保留旧值。
- 在所属线程串行修改掩码、匹配和分发。切换前停止对应的绘制，取消按下中的手势，释放旧对象后再按新设置重绘。关闭取景叠层也要提交旧层清除。注册表不持有显示对象，不会自动修改相机设置或重绘。
- 菜单按 `zp_registry_match(registry, output->target, scope, view->page)` 选出候选。使用确切页号或不修改状态的 `match` 谓词。宿主先统一页号的来源，避免把扩展菜单内部的视图编号当作原厂页号。取景单独查 `ZP_OVERLAY`，页号固定为 0，返回的 `overlay` 由取景适配器按约定解释为 `const ZfPlugin *`。
- 没有匹配、同一页被多个插件认领、整页与单行重叠，或同一取景层出现多个候选时，返回空指针，当前范围保留原厂绘制。匹配成功后仍须用实际视图调用 `zp_open` 或插件专用的打开函数。检查失败直接回退，不尝试第二个插件。

## 事件分发

1. 输入到达时，用 `ZpTicket ticket = zp_registry_ticket(registry, output, ZP_PAGE, view);` 记录输出、页号、显示与页面代次、旁路状态及本屏菜单配置版本。与原始事件一起入队。跨线程采集时由宿主同步状态，避免与配置更新并发读写。
2. 处理时调用 `zp_registry_input(registry, output, ticket, session, view, frame, event)`。使用最近一次已提交的帧，坐标为实际输出像素。切屏、页面变更或本屏菜单开关变化后，旧事件被消费。只改另一块屏或取景叠层不会中断当前页面手势。切屏要更新 `output->epoch`，重建页面或替换注册表要更新 `view->generation`。
3. 仅活跃且匹配的整页会话接收插件事件。当前的单行事件返回 `ZP_DEFAULT`。失效会话保留原厂输入，已被插件捕获的手势在结束时消耗掉剩余事件。收到 `ZP_DEFAULT` 只调用一次默认处理，`ZP_CONSUMED` 直接结束。其他回复由控制器检查目标和权限后执行一次，不再重放原事件。

## 扩展菜单

[Issue #11](https://github.com/YCX81/z8-extended/issues/11) 的第一阶段保留行序、文本、焦点、滚动、动作、确认和安全旁路。当前示例以原生绘制命令实现这部分范围。没有引入 LVGL、外部检出参数或新的固件分区。

1. 宿主只在受支持的列表行绘制入口尝试插件。旁路时直接调用原厂，不分配插件资源。帮助、未适配页面和无效行保持原状。
2. 从已绑定的原厂控件构造 `ZpView`。设置 `page = 0x05D5`，有效代次，尺寸 632 × 56，`count = 1`。唯一的 `ZpItem` 使用该行 ID、已含动态值的本地化文字资源和灰显标记。选中时 `focus` 取该行 ID，否则为 0。`zp_menu_bind` 构造的整页视图不能直接传入。
3. 用临时会话调用 `zp_open`、`zp_compose` 和 `zp_scene`。提前检查文字、缓冲区和边界。提交时只更新原行矩形，保留相邻行和滚动条。任一步失败都调用原行绘制函数恢复该行。结束后关闭会话。
4. 单行会话不接收 `zp_input` 或 `zp_output_input`。整页自绘会话即使没有命中区也会消费触摸。原厂继续处理触摸、按键、拨轮和所有设置动作。行绘制回调内不另挂页面、不重复获取 GUI 锁、不启动动画时钟。

## 整页与浮窗

整页插件可以自己定义命中区、事件和过渡曲线。作者只需实现要改变的部分。插件返回动作意图，宿主验证对应控件仍可用，再执行一次动作。切换到 EVF 时按[输出代次](ui-output.zh-CN.md)取消旧手势、更新视口并恢复选中行。资源不足时回到原生页面，保留功能设置。

本地 H22 示例使用独立的页面会话，跳过扩展菜单。投稿源码和美术资源没有随仓库分发。

## 取景叠层

通用菜单呈现和双屏路由可以独立于主体数据和十字插件编译。可选的 [AF 适配器](../modules/ai-af/ui/z8_focus_subject.h) 只生成只读快照。叠层按目标调用绘制接口，并记录上一帧待清除的区域。十字插件决定样式与几何。它不选择主体、不推断合焦状态、不控制镜头。禁用或缺少插件时，宿主清理旧叠层并恢复原厂框。

运行 `bash tests/ui/menu.sh check` 分别检查独立行绘制、无叠层双屏路由、自定义叠层、十字插件及可选数据适配器。[注册表测试](../tests/ui/test_registry.c) 使用测试整页插件和实际扩展行、十字插件，覆盖双屏 64 种开关组合、冲突、事件过期、触摸透传和旧层清除。主机测试不覆盖物理显示或触控硬件。
