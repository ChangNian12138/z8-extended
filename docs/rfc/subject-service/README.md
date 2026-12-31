# EXPEED 7 Subject Service · RFC v0.2

**首版接口已冻结 · 不含可安装固件**　[Issue #13](https://github.com/YCX81/z8-extended/issues/13)

普通贡献者只需提交一个主体包。已有的高级算法完成生命周期、资源和写回权的交接后，可以保留自己的运行方式。

| 规范 | 冻结范围 | C11 头文件 |
|---|---|---|
| [01 · Subject Service](01-subject-service.md) | 恢复目标、资源声明、独立提交门控、侦测与 HUD 分别刷新 | [生命周期](include/e7_subject_service_v0.h) · [Port 事务](include/e7_subject_port_v0.h) · [运行时登记（探索性）](include/e7_runtime_registry_v0.h) |
| [02 · Subject Package](02-subject-package.md) | ZSP2 v2 字节不变，按主体、布局和部位映射选择策略 | [模型与集合](include/e7_subject_package_v0.h) · [ZSP2 适配](include/e7_zsp2_adapter_v0.h) |
| [03 · AF Extensions](03-af-extensions.md) | 第 4 节的同帧双眼接口 | [双眼接口](include/e7_af_strategy_v0.h) · [事件接口（探索性）](include/e7_af_extensions_v0.h) |

### 冻结范围与兼容性

首版冻结主体服务与 Port 事务、内部包视图、ZSP2 v2 适配规则和可选的同帧双眼接口。后续若改变接口语义或布局，须更新对应源修订号。异步事件接口、开机后装载运行时和多模型分发容器留待后续评审。示例 JSON 只用于说明和测试。

### Frozen interfaces

RFC v0.2 freezes the service lifecycle, Port transactions, package view, ZSP2 v2 adapter and optional same-frame eye profile. Service, Port and package remain at source revision 5. ZSP2 v2 stays byte-compatible. The asynchronous event adapter, post-boot runtime loading and a new multi-model container remain exploratory.

Eye revision 3 preserves the layout but changes eye admission and occlusion handling. Recompile both sides and reject mismatched revisions. On the documented 754 path, measure the longer side after inverse ROI mapping and edge trimming. An explicit empty pick suppresses ordinary fallback for that frame. See [AF §4](03-af-extensions.md) and the [host examples](tests/eyes.c).

### 自 v0.1 以来的主要变化

- 策略按主体 ID、网络布局和部位映射登记。三者不变时，单独更新权重无需更新固件。
- 主体可由多个模型或可选纯数据角色（如 `RANK` 校准表）组成，也可以解析单容器内的多个子网或固件原生算法。原生算法须声明占用的引擎、模型、挂点和写回权。
- 切换流程加入设备读回、恢复目标和故障隔离，并把协处理器代码与数据分开处理。
- 协处理器握手后仍须等到 `commit` 才开放外部提交。侦测会话与 HUD 图标分别刷新，重试和发布时均核对当前代次。机内格式化不等于拔卡。
- 模型可以来自机内存储。它重新挂载时，已生效的主体保持不变，只重试未完成的读取。
- 切换途中拔卡时，即使尚未写入也恢复原厂。原生运行时的开机后装载列为探索性内容。
- `pick` 可返回主眼和可选副眼，也可在保护帧主动不选眼。候选带同帧父框。754 示例采用 ROI 反变换和裁边后公共平面上的长边门槛。

服务、Port 和包视图保持源修订 5，事件接口保持修订 4。**双眼接口采用源修订 3**，结构布局不变。使用者需按新语义核对实现并重新编译，注册时检查修订号。

### 本轮新增的主机检查

[双眼示例](tests/eyes.c)对已映射的宽高、7 次保护输出及普通回退分别断言，使用预设结果检查消费行为，未执行 BH-02d 策略。[切换模拟](tests/switching.c)区分协处理器就绪与外部放行，单独模拟侦测已生效、图标待更新，并在重试和发布两个时点分别更换四个代次。这些检查不覆盖真实并发或硬件时序。

### 既有验证记录

下表为 [v0.2 评审基线](https://github.com/YCX81/z8-extended/tree/1e5a226fa2950cf1676916c7093b6bd0adaa76ed/docs/rfc/subject-service) 的结果。定稿后的验收条件见 [服务第 7 节](01-subject-service.md) 和 [AF 第 5 节](03-af-extensions.md)。

| 层次 | 结果 | 未覆盖 |
|---|---|---|
| 头文件与契约 | 7 个头文件通过主机和 AArch64 freestanding C11 检查。契约、运行时登记、双眼与 FurryKON 用例在 ASan/UBSan 下通过。 | 真实策略实现 |
| 切换顺序 | [参考流程](tests/switch_ref.h)在模拟设备上运行 2,408 次，含每一步的单次与两次失败。另试验 4,800 次拔卡和 144 次机内存储重新挂载。未出现半写模型开门、双重写回或资源泄漏。 | 并发、时序、真实门控 |
| ZSP2 到包视图 | 真实 V3.3C 文件经现有读取器转为 `E7Package`，匹配到 `bh-02d` 登记名。 | BH-02d 本身尚未接入 |
| 既有 Z8 源码 | [桥接测试](tests/z8_bridge.c)经事件传递观测，调用原有 Bird AF、VIP 和裁剪几何函数，含晚两帧使用、过期和槽位复用。 | 设备队列、推理、镜头闭环 |
| 原工程基线 | z8-extended `192f35e` 的 23 组主机测试通过。 | 该工程未加载本稿 |
| 离线数据 | [754 比对](evidence/754-comparison.json)与[鸟类资产](evidence/bird-assets.json)均可用附带脚本复现。 | 识别率、跨机身装载、实拍合焦 |

Z5II 与 Z6III 的观察来自各自作者的独立报告。[BH-02d 参考场景](https://github.com/YCX81/z8-extended/issues/13#issuecomment-8191173192)给出预期行为。冻结版接口尚未在机身上验证。

### 复核方法

```sh
sh tests/run.sh
sh tests/run_z8.sh "$Z8_SRC"
sh tests/run_zsp2.sh "$READER_DIR" furrykon.ZSP
```

第一项只需 Clang。第二项需要 z8-extended 源码（若在 `docs/rfc/subject-service` 目录内运行可省略参数），在 Apple Silicon 主机上验证。第三项需要 ZSP2 读取器 `zsp2.h` 和使用稳定 ID 的 FurryKON 导出文件。

以下脚本使用 Python 3.9+ 标准库，输入文件需自备，不随本稿分发。物理表 `subject_layout.inc` 的 SHA-256 为 `1673068407a82159cadaffe2ac37eac8636b64341d35c38e8b9698c384b0ed5f`，通道表取自 [FurryKON](https://github.com/ye602a/FurryKON/blob/3515408d1bb99702c1b13fc5c121e269f4cf033c/z5ii/sd_loader/src/fk_spans.inc)，鸟类资产取自 [expeed7-models](https://github.com/YCX81/expeed7-models)。

```sh
python3 tests/check_754.py --layout subject_layout.inc --spans fk_spans.inc \
  --stock stock754.bin --v33c v33c.bin --legacy legacy.ZSP --stable stable.ZSP
python3 tests/check_bird.py --layout subject_layout.inc --stock stock744.bin \
  --finder BIRDFIND.BIN --examiner BIRDEXAM.BIN
```
