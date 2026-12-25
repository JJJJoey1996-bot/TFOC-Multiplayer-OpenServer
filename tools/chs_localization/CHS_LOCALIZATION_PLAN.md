# 《变形金刚：塞伯坦的陨落》简体中文汉化实施规划

> 本文档用于指导后续新开对话中的 Agent（或多 Agent 协作）安全、稳定地完成 PC 版《变形金刚：塞伯坦的陨落》（*Transformers: Fall of Cybertron*）完整简体中文汉化，并修复中文字符在字幕、界面、多人玩家昵称中的方块（`□`）与乱码问题。

---

## 1. 目标、测试目录与硬性约束

### 1.1 测试与开发目录
- **唯一测试游戏目录**：`<FOC_ROOT>\Transformers - Fall of Cybertron`
- **汉化工程与发布目录**：`<FOC_ROOT>\CHS PATCH`
- **已有逆向知识库（只读参考，禁止写入中文 prose）**：`<FOC_ROOT>\TFOC_RE_DB\`
  - 核心参考：`AGENT_HANDOFF.md`、`evidence\coalesced_int.json`、`scripts\decode_all_coalesced.py`
- **现行联机补丁目录（严禁污染）**：
  - `<FOC_ROOT>\FIX\`
  - `<FOC_ROOT>\steam foc multiplayer fix\`
  - `D:\Steam\steamapps\common\Transformers Fall of Cybertron\`（验收前不要动正式 Steam 目录）

### 1.2 完全兼容联机补丁的硬性要求
1. **绝不修改**以下联机与启动器组件：`TFOC_Launcher.exe`、`tfoc_server.exe`、`tfoc_steam_relay.exe`、`Binaries\plugins\TFOCFix.asi`、`Binaries\winmm.dll`（Gyro4All）、`tfoc_fix.ini`、`Binaries\TFOC.exe`。
   - 例外：仅当排查证实**玩家昵称乱码**确实发生在 `dinput8.dll` 或 `tfoc_server.exe` 编码转发层时，才允许提出最小化编码修复方案，并必须通过 `tfoc_server.exe --self-test` 及双端兼容性回归（确保汉化版与英文原版可正常互通联机）。
2. **绝不修改** `TransGame\Config\PC\Cooked\Coalesced.ini`（避免与补丁参数或联机设置冲突）。
3. **汉化必须做成独立、可逆的覆盖包**：只包含本地化文本与字库文件，并附带原版文件备份与一键安装/还原脚本。
4. **联机兼容验收红线**：装汉化后，与**未装汉化的原版英文客户端**互相匹配、建房、进多人对战与生存模式、发送邀请、显示玩家昵称均不得出错或闪退。

---

## 2. 技术路线（唯一推荐方案）

### 2.1 原生资源替换方案：`Coalesced.int` + `UI_GFxFonts_p.xxx`（必要时加 `EngineFonts.xxx`）

| 维度 | 原生文件方案（采用） | 运行时 Hook 注文本/字体（拒绝） |
| --- | --- | --- |
| 稳定性 | 最高（UE3 原生加载，零额外 Hook） | 低（Scaleform 动态注字体易丢字、闪退、显存泄漏） |
| 联机/启动器兼容 | 100% 兼容，不影响帧率、陀螺仪、中继 | 易与 D3D9 叠加层 / `TFOCFix.asi` / `Gyro4All` 冲突 |
| 维护成本 | 低（文本表集中，可脚本校验重打包） | 高（多处渲染入口拦截，脆弱） |
| 可逆性 | 只需备份/还原 2～3 个文件 | 需改动 DLL 与加载链路 |

### 2.2 已验证的底层事实（可直接复用）
1. **文本包**：`TransGame\Localization\Cooked\PC\Coalesced.int`（原版 `758,299 B`，共 `30` 个条目、合计约 `562,200` 字符）。
   - 同目录自带 `Coalesced.RUS`（`1,073,589 B`），证明引擎原生支持非 ASCII（UTF-16LE）本地化文件。
   - 完整加密算法已在 `TFOC_RE_DB\AGENT_HANDOFF.md` 中验证并可无损解包（`assert pos == len(raw)`）：
     - **文件头**：`uint32_t total_fstrings`（`Coalesced.int` 为 `60` = `30` 对 `name/body`）。
     - **61 字节循环 XOR 密钥**：`"as;dwepo2345098]qw]{}p2039458pseasdfzcvvp;aseiurwefsdcfszdcvn"`
     - **`kidx` 规则**：跨整个文件所有**非 NUL 字符**连续递增，仅在文件开头归零。
     - **ASCII（`len > 0`）**：每个非 NUL 字节 `b ^= key[kidx % 61]; kidx += 1`。
     - **UTF-16LE（`len < 0`）**：**只对每个非 NUL `wchar_t` 的低字节**与 `key[kidx % 61]` 异或，高字节保持不变，`kidx += 1`。
   - **重打包要求**：写中文时将对应字符串存为 UTF-16LE（负 `len`，含结尾 `\0\0`）；先做“原样解包 → 原样重打包 → 字节/解码一致性校验”，再开始写入译文。
2. **字库包**（UE3 Cooked Package，魔数 `0x9E2A83C1`，版本 `846/181`）：
   - 主 UI / HUD / 大厅 / 字幕字库：`TransGame\CookedPC\UI_GFxFonts_p.xxx`（原版 `897,996 B`，当前为纯西文字库，**无 CJK 字形**）。
   - 引擎回退字库：`TransGame\CookedPC\EngineFonts.xxx`（原版 `29,802 B`，用于部分引擎调试/3D 文字/旧 UI，按实测决定是否同步替换）。
   - **注意**：绝不要动那 `219` 个 `*_LOC_int.xxx` 文件（主要是英文语音库与贴图），纯文字汉化无需改动它们，避免包体暴涨与崩溃风险。

### 2.3 字库制作关键规范
1. 必须完整解包 `UI_GFxFonts_p.xxx` 查明内部 **Scaleform GFx / SWF** 的字体导出名（ExportName / FontName）、字重（Regular / Bold / Italic）、以及是否包含按键图标字形（**按键图标与符号区必须保留，绝不能覆盖掉！**）。
2. 重建时严格保持 UE3 包内对象名、依赖关系与导入导出表结构一致；仅替换/扩充 CJK 字形，并核实 `TFOC.exe` 是否存在对 `.xxx` 的尺寸或 CRC 校验（如存在，只记录并最小化适配）。
3. 控制字库体积：避免塞入完整数万字 Pan-CJK 大字体撑爆 32 位地址空间或增加进图卡顿；采用**精准子集**（详见第 3 节）。

---

## 3. 开源字体选型（契合变形金刚 / 赛博坦科幻美学）

严格选用 **SIL Open Font License 1.1（SIL OFL 1.1）** 开源协议字体，并在发布目录附上原字体 `OFL.txt` 许可证文件。

| 用途 | 推荐字体 | 协议 | 美学与工程理由 |
| --- | --- | --- | --- |
| **主字体（HUD / 菜单 / 字幕 / 昵称）** | **更纱黑体（Sarasa UI SC / Sarasa Gothic SC）** | SIL OFL 1.1 | 汉字基座为思源黑体，西文/数字融合 **Inter / Iosevka**，中英混排高度对齐、几何感强、小字号清晰锐利，非常贴合赛博坦工业 HUD |
| **备选主字体（高兼容性基座）** | **思源黑体（Source Han Sans SC / Noto Sans SC）** | SIL OFL 1.1 | 7 字重齐全（建议游戏内用 Regular + Medium/Bold），在低分辨率/透明 HUD 上抗锯齿表现最稳，且与联机启动器字体视觉统一 |
| **大标题 / 模式名（可选点缀）** | **得意黑（Smiley Sans）** | SIL OFL 1.1 | 窄体微斜切角，带速度感与机械未来感，仅用于大标题（禁止用于小号正文与字幕，避免阅读疲劳） |

> **禁止选用**：非开源商用受限字体，或声明限制重打包/嵌入修改的字体。注意：如从思源/更纱导出子集，衍生字库同样保留 SIL OFL 1.1 声明与版权信息。

### 字符集子集策略（兼顾汉化与中文昵称）
字库必须覆盖以下全部字符，防止“汉化字正常、但玩家起生僻字昵称仍变方块”：
1. 原版 `UI_GFxFonts_p.xxx` 中已有的全部拉丁字母、数字、西欧重音字符、符号、**手柄/键鼠图标字形**。
2. 全部译文实际使用到的汉字与中文标点（构建脚本自动扫描汇总）。
3. **GB2312 全部常用/次常用简体中文（6,763 字）** + 高频繁体/日文假名（选配，按最终 SWF/Texture 体积评估；建议最终 `UI_GFxFonts_p.xxx` 控制在 6～18 MB 以内）。
4. 实测验证：因为当前补丁已开启 `LAA 4GB` 且 `TexturePoolSizeMB=1024`，但仍需监控进多人大厅后的 `TFOCFix.log` 内存占用，确保无明显暴涨。

---

## 4. 专项修复：汉字、字幕与玩家昵称「方块 / 乱码」

目前已知现象分为**两类独立根因**，必须分别排查并验证闭环：

### 4.1 方块（`□`）与空白 —— 字体缺字问题
- **根因（已证实）**：测试目录与 Steam 目录的 `UI_GFxFonts_p.xxx`（`897,996 B`, SHA1 `c279931db4ef`）与 `EngineFonts.xxx`（`29,802 B`, SHA1 `f4f11ef90aa5`）均为原版纯西文字库，不包含 CJK 字形。
- **修复**：替换第 2、3 节所述的开源中文字库子集。
- **验收**：以下位置显示中文均无方块、无截断、无模糊：主菜单、暂停菜单、剧情字幕、多人武器/职业界面、大厅玩家列表、好友列表、对局内头顶 ID、击杀播报、聊天/通知提示。

### 4.2 乱码（奇怪符号 / 拆字） —— 编码错配问题
- **根因（已初步定位）**：`dinput8.dll`（`GetPersonaName` / `GetFriendPersonaName`）与 `tfoc_steam_relay.exe` 按 **Steam 标准 UTF-8** 传递玩家昵称；但 2012 年英文版 `TFOC.exe` 在部分显示路径或 Demonware 通道中可能按 **ANSI / Latin-1 单字节**解码，导致一个 3 字节 UTF-8 汉字被拆成 3 个乱码字符。
- **必须逐点排查的路径清单**（写进自测报告，不得盲改）：
  1. **游戏内好友列表**（`ISteamFriends011::GetFriendPersonaName` / `GetPersonaName` 返回给 `TFOC.exe` 的缓冲区如何转成 `FString` UTF-16LE）。
  2. **大厅成员列表 / 房间列表**（检查 `tfoc_server.exe` `build_push_channel_msg` 的 `sender_name` 与 `createSession` 传入的 `host_name` 字节编码）。
  3. **对局内 3D 头顶昵称、计分板、击杀信息**（检查 UE3 `PlayerReplicationInfo.PlayerName` 走 `EngineFonts` 还是 `UI_GFxFonts_p`、UTF-8 还是 ANSI/UTF-16）。
  4. **剧情字幕 / UI 文本**（检查 `Coalesced.int` 以 UTF-16LE 重打包后是否完全正常，有无字节序/BOM/换行异常）。
- **修复原则**：
  - 优先核实 `TFOC.exe` 对应函数的真实期望编码（反汇编 `0x006B7AE0..0x006B7B69` 等 `SteamFriends` 调用点与 `FString` 转换函数 `ANSI_TO_TCHAR` / `UTF8_TO_TCHAR`）。
  - **最小化精准修复**：若 `TFOC.exe` 误用 `ANSI_TO_TCHAR` 解码 UTF-8，在 `TFOCFix.asi`（首选不碰联机协议）或 `dinput8.dll` 对应单一转换点修正为正确的 UTF-8 → UTF-16LE 转换，同时保证英文/数字/符号 100% 原样不变。
  - **兼容性注意**：原版未打字库的英文玩家看到中文昵称仍可能是方块，但**不能**因为编码修正导致对方闪退、掉线或匹配异常。

---

## 5. 汉化范围与 `Coalesced.int` 真实文本清单

共 `30` 份文本表、合计 `562,200` 字符（数据来自 `TFOC_RE_DB\evidence\coalesced_int.json`）。按优先级分批推进：

### P0 — 多人模式与核心 UI（必须 100% 完成）
| 条目 | 字符数 | 行数 | 内容说明 |
| --- | ---: | ---: | --- |
| `TransGame\Localization\INT\UIText.int` | 40,507 | 1,040 | 主菜单、大厅、设置、匹配、多人模式界面、提示弹窗 |
| `TransGame\Localization\INT\TransContent.int` | 4,172 | 122 | 多人职业、武器、技能、装备、强化、DLC 内容名 |
| `TransGame\Localization\INT\Descriptions.int` | 2,911 | 61 | 物品、武器、能力、角色说明 |
| `TransGame\Localization\INT\TransGame_PC.int` | 2,096 | 25 | PC 键位、图像、控制专属设置 |
| `TransGame\Localization\INT\UIText_PC.int` | 待统计 | 待统计 | PC 版专属 UI 文本 |
| `TransGame\Localization\INT\OnlineSubsystemDemonware.int` | 待统计 | 待统计 | 联机报错、连接状态、邀请、房主迁移提示 |
| `TransGame\Localization\INT\DLCMaps__TransGame.int` | 817 | 22 | DLC 地图与扩展名称 |
| `Engine\Localization\INT\Engine.int` / `Core.int` / `GFxUI.int` / `Startup.int` / `Launch.int` | ~22,000+ | ~470+ | 引擎级提示、断线/连接信息、启动与按钮提示 |
| `TransGame\Localization\INT\Engine.int` / `GFxUI.int` / `HM_Engine\Descriptions.int` | ~11,000+ | ~260+ | 游戏层错误与通用界面文本 |

**多人模式必查覆盖项清单（逐项打钩验收）**：
- [ ] 多人主菜单（公共比赛、私人比赛、自定义角色、显像一号商店、挑战、排行榜、好友）
- [ ] 全部 PVP 模式名与简介（团队死斗、征服/占点、夺旗、猎头等，以及被解锁的隐藏模式名）
- [ ] 生存模式 / 升级模式（Escalation）：地图名、波次、商店、技能、复活、结算
- [ ] 四大职业：侦察兵、破坏者/战士、科学家、泰坦（及其专属技能与升级）
- [ ] 全部主/副武器、重武器、配件、涂装、装甲部件、DLC 部件与解锁条件文案
- [ ] 匹配状态提示（正在搜索对局、正在连接、正在与显像一号通信、房主迁移中、房间已满、收到邀请等）
- [ ] 全部设置项（显示、画质、音频、控制、键位绑定、辅助瞄准、字幕开关）

### P1 — 剧情战役、对白字幕与任务文本
| 条目 | 字符数 | 行数 | 内容说明 |
| --- | ---: | ---: | --- |
| `TransGame\Localization\INT\Switchboard.int` | 240,785 | 3,595 | 全游戏核心对白/任务/战斗提示字幕库（最大条目） |
| `TransGame\Localization\INT\TransGame.int` | 187,478 | 3,706 | 剧情、多人混合核心词条（含武器/挑战/系统/升级说明） |
| `TransGame\Localization\INT\Subtitles.int` | 6,824 | 96 | 过场动画字幕 |

### P2 — 平台残留/辅助条目（视引用情况最小化处理）
- `UIText_360.int`、`UIText_PS3.int`、`TransGame_360.int`、`TransGame_PS3.int`、`Engine_360.int`、`Engine_PS3.int`、`OnlineSubsystemGameSpy.int`、`XWindow.int` 等。
- 原则：若 PC 界面可能回退引用其中词条则同步翻译；纯粹主机平台独有键位提示可保持与 PC 一致或仅校对不破坏格式。

> 注：翻译前需写脚本对 `Coalesced.int` 做一次全量去重、占位符提取与分组导出（建议 JSON/CSV 中间格式），避免直接手改巨型 `.int` 文件导致漏行或破坏 INI 结构。

---

## 6. 翻译规范与变形金刚官方术语表

### 6.1 最高优先级原则
1. **专有名词、人名、派系、地点、舰船、经典武器/概念**：**优先采用变形金刚官方简体中文译名**（孩之宝中国官方 / 央视或上译经典译名 / 塞伯坦系列主流权威设定集）。
2. **必须联网二次核验**：遇到本表未收录的角色、武器、地图、皮肤、技能名词，负责术语的 Agent **必须通过联网搜索确认官方译名**（如变形金刚 Wiki/萌娘百科/孩之宝官方资料），并将来源/依据记录进 `CHS PATCH\GLOSSARY.md`。
3. **无官方译名的新词**：严格遵循硬派机械科幻、军工与赛博坦语感（简洁、硬朗、短促，避免网络烂梗、过度古风或机翻直译长句）。
4. **UI/设置/功能提示语**：符合中文玩家直觉与动作射击游戏习惯，字数尽量精简防止 UI 按钮/HUD 溢出。例如：
   - `Connecting...` → **连接中……**
   - `Communicating with Teletraan 1...` → **正在与显像一号通信……**
   - `Upgrade Weapon` → **升级武器**
   - `Loadout` / `Configure Loadout` → **装备配置** / **配置装备**
   - `Matchmaking` → **匹配对局**
   - `Host Migration` → **房主迁移中**
   - `Join Game` / `Deny Request` → **加入游戏** / **拒绝请求**
   - `Respawn` → **重生**
   - `Escalation` → **升级模式**（或注明为“生存/升级模式”，全游戏保持**唯一统一译名**！）

### 6.2 已联网核验的基础官方术语表（启动基线）

> 实施阶段需在此基础上扩展成完整 `CHS PATCH\GLOSSARY.md` 并全项目锁定统一。

#### 阵营与核心概念
| 英文 | 统一简体中文译名 | 备注 |
| --- | --- | --- |
| Autobots | 汽车人 | 官方大陆通用 |
| Decepticons | 霸天虎 | 官方大陆通用 |
| Cybertron | 塞伯坦 / 赛博坦 | **实施前需全项目二选一并锁定**（官方多用“塞伯坦”） |
| Energon | 超能量体 / 能量块 | 视语境（资源简称“超能量”，实体块“能量块”） |
| Dark Energon | 暗超能量体 | 统一 |
| Teletraan 1 / Teletraan I | 显像一号 | 官方 G1/游戏通用 |
| Space Bridge | 太空桥 | 官方通用 |
| Matrix of Leadership | 领导模块 | 如剧情出现需统一 |
| AllSpark | 火种源 | 如出现需统一 |
| Iacon | 铁堡 | 汽车人首都 |
| Kaon | 卡隆 | 霸天虎主城 |
| The Ark | 方舟号 | 汽车人飞船 |
| The Nemesis | 报应号 | 霸天虎战舰 |
| Trypticon | 铁甲龙 | 霸天虎巨型城市金刚 |
| Metroplex | 猛大帅 | 汽车人巨型城市金刚 |

#### 主要角色、机器恐龙、战车队与虫族
| 英文 | 统一简体中文译名 | 阵营/组合 |
| --- | --- | --- |
| Optimus Prime | 擎天柱 | 汽车人 |
| Bumblebee | 大黄蜂 | 汽车人 |
| Ironhide | 铁皮 | 汽车人 |
| Jazz | 爵士 | 汽车人 |
| Alpha Trion | 钛师傅 | 元老 |
| Grimlock | 钢锁 | 机器恐龙队长（暴龙） |
| Snarl | 飞标 | 机器恐龙（剑龙）※待二次核验 |
| Slag | 铁渣 | 机器恐龙（三角龙） |
| Swoop | 嚎叫 | 机器恐龙（翼龙） |
| Sludge | 淤泥 | 机器恐龙（雷龙） |
| Megatron | 威震天 | 霸天虎领袖 |
| Starscream | 红蜘蛛 | 霸天虎副官 |
| Soundwave | 声波 | 霸天虎 |
| Shockwave | 震荡波 | 霸天虎 |
| Bruticus | 混天豹 | 战车队合体金刚 |
| Combaticons | 战车队 | 霸天虎分队 |
| Onslaught | 袭击 | 战车队队长 |
| Brawl | 吵闹 | 战车队 |
| Swindle | 诈骗 | 战车队 |
| Vortex | 旋风 | 战车队 |
| Blast Off | 爆炸 | 战车队 |
| Insecticons | 机器昆虫 | 霸天虎分支 |

#### 多人职业与代表性术语（需在 M0 阶段核对原版 `TransContent.int` 精确英文名）
| 英文 | 建议统一译名 | 备注 |
| --- | --- | --- |
| Infiltrator | 侦察兵 | 隐身/机动 |
| Destroyer | 破坏者 | 重火力/高甲（或“战士”，全项目统一） |
| Scientist | 科学家 | 飞行/支援 |
| Titan | 泰坦 | 重装防御/团队增益 |
| Escalation | 升级模式 | 合作波次防守模式（与“生存模式”统一口径） |
| Team Deathmatch | 团队死斗 | PVP |
| Conquest | 征服模式 | PVP 占点 |
| Capture the Flag | 夺旗模式 | PVP |
| Headhunter | 猎头模式 | PVP |
| X18 Scrapmaker | X18 碎屑制造者 / X18 碎片制造者 | 按武器全表统一风格 |
| Nucleon Charge Rifle | 核子充能步枪 | 统一 |
| Energon Harvester | 超能量收割者 | 统一 |

### 6.3 格式化与占位符保护红线（脚本强制拦截）
以下内容在译文中**必须与原文 100% 数量和名称一致**，否则打包脚本直接报错退出：
- 格式化占位符：`%s`、`%d`、`%i`、`%f`、`%.1f`、`{0}`、`{1}`、`{PlayerName}`、`\` 序列等。
- UE3 / Scaleform 控制与图标标签：`<font ...>`、`</font>`、`<img ...>`、`[BUTTON]`、转义换行 `\n`、`\r\n`。
- INI 键名、节名（`[Section]`）、`Key=` 等号左侧标识严禁翻译或改变大小写。

---

## 7. 多 Agent 分工与交叉校对架构

为了保证 56 万字符规模的汉化质量与术语高度一致，建议新对话采用**分角色、流水线式多 Agent 协作**：

| Agent 角色 | 核心职责 | 产出物 |
| --- | --- | --- |
| **1. 主控统筹 Agent（Orchestrator）** | 拆解任务、调度里程碑、把控联机兼容性红线、执行最终验收与汇总报告 | 进度日志、验收报告 |
| **2. 工程与字库 Agent（Tech/Font）** | `Coalesced.int` 双向编解码器、`UI_GFxFonts_p.xxx` / `EngineFonts.xxx` 解包替换、子集构建、玩家昵称乱码定位与最小化修复 | `tools\` 脚本、字库包、编码诊断报告 |
| **3. 术语官 Agent（Terminology）** | 联网核验变形金刚官方译名（人物/地点/武器/技能/模式/职业），维护唯一权威术语表并回答翻译组疑难 | `GLOSSARY.md`（锁定版） |
| **4. 翻译组 Agent A（多人/UI/系统）** | 负责全部 P0：`UIText*`、`TransContent`、`Descriptions`、`OnlineSubsystemDemonware`、`Engine*`、`GFxUI` 等 | P0 译文 JSON |
| **5. 翻译组 Agent B（剧情与字幕）** | 按章节切片并发翻译 `Switchboard.int`、`TransGame.int`、`Subtitles.int`（保证角色口吻：擎天柱庄重、威震天霸气、大黄蜂干练、钢锁狂野粗犷、声波机械冷静） | P1 译文 JSON |
| **6. 独立校对与 QA Agent（Reviewer）** | **必须独立于翻译 Agent**：① 跑自动校验脚本（占位符/标签/长度/编码/未翻译残留/术语违背）；② 人工抽检与重点全审（全部 P0 UI + 关键剧情）；③ 检查 UI 按钮溢出风险与语病 | 校对修订列表、QA 通过报告 |

**工作流闸门**：
1. 未锁定 `GLOSSARY.md` 前，禁止大批量翻译。
2. 未跑通“最小 5 词汉化 + 中文字库 + 中文昵称不乱码不方块”前，禁止进入 P1 大规模翻译。
3. 未通过自动占位符/术语校验脚本前，禁止生成发布包。

---

## 8. 自启自测流程（供新对话 Agent 直接执行）

> 测试目标目录固定为：`<FOC_ROOT>\Transformers - Fall of Cybertron`

### 8.1 前置备份（强制执行一次）
在修改任何文件前，将以下原版文件备份至 `<FOC_ROOT>\CHS PATCH\backup_orig\` 并记录 SHA1：
- `TransGame\Localization\Cooked\PC\Coalesced.int`
- `TransGame\CookedPC\UI_GFxFonts_p.xxx`
- `TransGame\CookedPC\EngineFonts.xxx`

### 8.2 自动化静态校验（每次打包必跑）
1. `Coalesced.int` **无损往返测试**：对原版执行 `decode -> encode -> decode`，断言与原版 30 个条目完全一致。
2. **译文质量门禁脚本**：
   - 全部 `Key` / `[Section]` 100% 匹配原版。
   - 占位符（`%s`/`%d`/`{0}`）、XML/HTML 标签、转义符 100% 匹配。
   - 检查 `GLOSSARY.md` 关键专有名词零混用（如同时出现“塞伯坦”和“赛博坦”则报警）。
   - 检查无非法控制字符、无残留乱码（`` / Mojibake）。
   - 统计缺字率：确保译文 100% 字符均在字库子集中存在。
3. **联机组件自检**：如排查乱码改动了 `tfoc_server.exe` 或 `dinput8.dll`，必须重新编译并跑 `tfoc_server.exe --self-test` 通过。

### 8.3 游戏自启自测（运行态验证）
1. **启动前清理**：确认没有残留的 `TFOC.exe` / `tfoc_server.exe` / `tfoc_steam_relay.exe`。
2. **通过启动器或直启测试**：
   - **纯单机/界面/字幕测试**：可用 Python `subprocess.Popen` 启动 `Binaries\TFOC.exe`（工作目录 `Binaries\`），轮询检查进程存活 ≥ 20 秒、无崩溃窗口，读取 `Binaries\plugins\TFOCFix.log` 确认无异常、内存占用正常（`[HEALTH]`），**退出前必须 `terminate()` / `wait()` 清理进程，不留僵尸进程**。
   - **带联机/昵称测试**：先将 `tfoc_fix.ini` 的 `PlayerName` 临时设为含常用与较偏汉字的测试昵称（如 `擎天柱测试_月野mei`），通过 `TFOC_Launcher.exe` 启动，检查 `tfoc_net.log`、`tfoc_server.log`、`TFOCFix.log` 确认：
     - `GetPersonaName` / `GetFriendPersonaName` 传输字节正确；
     - 无崩溃、无 `.dmp` 生成；
     - **测完务必恢复用户原来的 `PlayerName` 和日志开关状态**。
3. **截图与可视化核验**：
   - 用窗口截图抓取主菜单、设置菜单、多人大厅、好友列表、自定义装备界面、剧情字幕截图，用视觉模型/人工逐张确认：
     - **无 `□` 方块、无 `?`、无乱码**；
     - **手柄/键鼠图标正常显示（未被字库覆盖损坏）**；
     - **按钮文字不截断、不严重重叠、不超出边框**；
     - **字体风格锐利、清晰、符合原版赛博坦视觉美学**。
4. **双端联机回归测试（可与用户配合或利用 `D:\Sandbox\FOC_Dev2`）**：
   - 场景 A：汉化版 + 汉化版（双方中文昵称）进入公开 TDM 与生存模式，确认大厅/好友列表/头顶 ID/击杀信息均无方块无乱码、能正常开局。
   - 场景 B：汉化版 + 原版英文端（混合匹配），确认仍能正常搜索、加入、邀请、开局、不闪退。
5. **一键还原测试**：运行还原脚本后校验 3 个原版文件 SHA1 与 `backup_orig\` 100% 一致，且能正常启动英文原版。

---

## 9. 阶段里程碑与建议目录结构

### 9.1 里程碑
- **M0 — 环境、备份与编码调研**：完成原版备份与 SHA1 记录；写通 `Coalesced.int` 双向编解码器（往返校验 100%）；解包分析 `UI_GFxFonts_p.xxx` / `EngineFonts.xxx` 内部结构与字体导出名；定位玩家昵称乱码的具体解码点。
- **M1 — 最小闭环验证（POC）**：选定 SIL OFL 开源字库（首选 **Sarasa UI SC / 思源黑体 SC**），制作含 GB2312 + 保留图标字形的测试字库；只翻译主菜单 5～10 条 + 测试中文昵称 `擎天柱测试_月野mei`，在测试目录完成**无方块、无乱码、不闪退**自测。
- **M2 — 权威术语表锁定**：术语官联网核验全部人名/派系/地点/武器/职业/模式/技能，产出完整 `GLOSSARY.md`。
- **M3 — 全量 P0 多人/UI/设置汉化**：并发翻译 + 独立校对 + 自动化校验 + 实机逐界面截图核验（覆盖全部多人内容与联机提示）。
- **M4 — 全量 P1 剧情与字幕汉化**：并发切片翻译 `Switchboard.int`、`TransGame.int`、`Subtitles.int` + 术语一致性审查 + 关键章节实机字幕验证。
- **M5 — 联合回归与独立打包**：双端联机兼容性回归（含中文昵称）+ 一键安装/还原脚本 + 开源字体 `OFL.txt` 打包进 `<FOC_ROOT>\CHS PATCH\release\`。

### 9.2 建议的 `CHS PATCH\` 目录结构
```text
<FOC_ROOT>\CHS PATCH\
├── CHS_LOCALIZATION_PLAN.md      # 本规划文档
├── GLOSSARY.md                   # 联网核验后的权威变形金刚术语表（M2 产出）
├── PROGRESS.md                   # 阶段进度与问题记录
├── backup_orig\                  # 原版 Coalesced.int / UI_GFxFonts_p.xxx / EngineFonts.xxx + sha1.txt
├── tools\                        # 编解码、字库子集化、占位符/术语校验、截图自测脚本
├── work\                         # 解包后的源文本 JSON、分片译文 JSON、校对 diff
├── fonts\                        # 开源字体源文件与对应 OFL.txt 许可证
└── release\                      # 最终独立汉化覆盖包 + 一键安装.bat + 一键还原英文.bat + README.md
```

---

## 10. 附录：已验证逆向成果与问题排查速查（直接复用）

> 下面汇总了已验证、对汉化与乱码修复直接有用的逆向地址、工具与避坑点；更完整证据见 `<FOC_ROOT>\TFOC_RE_DB\`。

### 10.1 关键逆向文档与现成脚本导航
| 场景 / 遇到的问题 | 优先查阅 / 复用 | 说明 |
| --- | --- | --- |
| 规则、UE3 非标准编码、工具链路径 | `TFOC_RE_DB\AGENT_HANDOFF.md` | 必读；含 `dumpbin.exe` 路径与探测模板 |
| 直接解包参考 `Coalesced.int` | `TFOC_RE_DB\scripts\decode_all_coalesced.py` | **唯一推荐基准脚本**（勿用已废弃的 `crack_coalesced.py` / `decode_coalesced.py` / `fix_coalesced_int.py`） |
| 全量 30 份英文源文本对照 | `TFOC_RE_DB\evidence\coalesced_int.json` | 已验证 `pos == len(raw)` 无损解包 |
| 查类/字段偏移与 vtable | `TFOC_RE_DB\OFFSETS_STRUCTS.md`、`FUNC_TABLE.md` | 含 `UProperty` / `UFunction` / `Demonware` 全部已验证偏移 |
| 查 PC 移植缺陷与字体/UI 背景 | `TFOC_RE_DB\domains\05_pc_port_defects.md` | 含 `Coalesced` 加密与内存/显存说明 |
| 查“显像一号通信”与联机提示 | `TFOC_RE_DB\domains\06_offline_save_and_teletraan.md` | 含 `TnLoadProfileStatusMessageBox` 与 Demonware 服务映射 |
| 查好友列表 / 昵称 / 邀请链路 | `TFOC_RE_DB\domains\03_p2p_netcode_and_lag_comp.md` | 含 7.4～7.9 节最新实测与抓包结论 |

### 10.2 `TFOC.exe` 二进制与工具链事实（防踩坑）
- **三版已验证 SHA1（任何运行时地址改动必须校验并经 `exe_va()` 重定位）**：
  - 测试版（非 ASLR，`DllCharacteristics=0x8100`）：`8EEA849008624D203578A089240A71C6A903D322`
  - 原版 Steam（ASLR，`0x8140`）：`237F8BBD...`
  - 启动器修补后 Steam（LAA + 非 ASLR，`0x8100`）：`CCA0091812EAB1BA5E1247181EE28500B8035110`
- **x86 反汇编工具**：`C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe`
- **High Moon UE3 内存遍历陷阱**（做运行时调试/排查字幕或昵称内存编码时必须遵守）：
  - `GNames`：`0x019B1D20` —— **指针是 1 字节对齐打包的（`ptr & 3` 可能非 0），绝不能跳过非 4 字节对齐指针**；ASCII 字符串在 `entry + 0x08`。
  - `GObjects`：`0x019B1D5C`（`TArray<UObject*>`）。
  - `UObject` 对象名索引：`(*(uint32_t*)(obj + 0x04)) >> 14`。
  - `GEngine`：`0x019D1FDC` → `GamePlayers (+0x428)` → `[0]` → `Actor (+0x2C)`（`PlayerController`）。
  - `FString`：磁盘上 `{ int32 len; bytes; }`（**负 `len` = UTF-16LE 字符数，含末尾 NUL**）；内存中 `{ wchar_t* Data; int32 Num; int32 Max; }`。
  - `Coalesced` 区分：`Coalesced.ini` 为 `15` 对（头 `30`），`Coalesced.int` 为 `30` 对（头 `60`），**不要混淆**。

### 10.3 中文昵称乱码排查直接入口
- **代理代码位置**：`<BUILD_SCRATCH>\tfoc_fix\`
  - `tfoc_net_proxy\dllmain.cpp`（`dinput8.dll`）：`ISteamFriends011` Hook 了 `slot 0`（`GetPersonaName`）、`slot 3/4/5/6/7/10`（`GetFriendPersonaName` 在 `slot 7`）、`slot 36/38`（`SetRichPresence` / `GetFriendRichPresence` `"sessionAndPresence"`）。
  - `tfoc_server\main.cpp`：`build_push_channel_msg()`（`push_type=7` 携带 `sender_name <= 63B`）、`build_push_session_invite()`（`push_type=6`，`msg` 字段本身为 UTF-16LE）。
  - `tfoc_steam_relay\main.cpp`：`kPktPeerHello`（`0x05`）同步 `name`（UTF-8）与 `rp`。
- **游戏内对应关键 VA**：
  - `0x006B7AE0..0x006B7B69`：`TFOC.exe` 实际调用 `GetFriendPersonaName`（`+0x1C`）的接收与转码/回退逻辑（返回空时会退回 `"%016llx"` 十六进制 ID）。
  - `0x0082585E..0x00825930`：`ReadFriendsList` 读取好友并映射 Demonware ID。
  - `0x009E1E7F` / `0x00851346`：`SetRichPresence` / `GetFriendRichPresence`（`"sessionAndPresence"`）。
  - `0x00F2026C -> 0x009739E0 -> 0x00910BE0`：接收 `push_type=7` 频道消息入口（含 `sender_name`）。
  - `0x00F2D8D0`：`bdSessionInvite::deserialize`（`push_type=6` 邀请消息，含 `sender_name` 与 UTF-16LE `msg`）。
  - `0x00F34B00`：`bdLog` 日志函数（可在 `tfoc_fix.ini` 临时开 `EnableBdLog=1` + `EnableDiagnosticLog=1` 抓完整 Demonware 日志，**测完记得关回 `0`**）。

### 10.4 现行补丁默认行为提示（避免误判为汉化 Bug）
- `UnlockAllDLC=1` / `UnlockAllProgression=1` / `UnlockStoreAndProgression=1`：测试目录已默认解锁全部 DLC、武器、护甲与商店内容（**正好方便一次性截全并检查所有多人内容的汉化**）。
- `UnlockHiddenPlaylists=0`：保持关闭；未完成的隐藏模式列表若被强开可能出现空菜单，**这不是汉化问题**。
- `DisableLobbyBestHost=1` & `MinRequiredPlayers=2`：已修复公开 PVP 倒计时分裂卡开局，支持 2 人开 PVP，可直接用于双端中文昵称与模式汉化实测。
- `TexturePoolSizeMB=1024` & `LAA 4GB`：已开启，有助于承载扩充后的中文字库贴图。

---

## 11. 给新对话 Agent 的启动提示

新开对话后可直接让 Agent 按以下步骤启动：
1. 先完整阅读本文件 `<FOC_ROOT>\CHS PATCH\CHS_LOCALIZATION_PLAN.md` 与 `<FOC_ROOT>\TFOC_RE_DB\AGENT_HANDOFF.md`。
2. 立即从 **M0（备份原版 + `Coalesced.int` 双向编解码往返校验 + 解包查看 `UI_GFxFonts_p.xxx` 内部结构 + 排查中文昵称乱码点）** 开始。
3. 在 **M1 最小验证（主菜单中文 + 中文昵称不方块不乱码）** 跑通前，不要启动全量翻译，也不要改动任何 `FIX\` / `steam foc multiplayer fix\` / `D:\Steam\` 文件。
