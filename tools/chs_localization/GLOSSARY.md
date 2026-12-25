# 《变形金刚：塞伯坦的陨落》简体中文汉化官方锁定术语表（GLOSSARY）

> **版本状态**：`LOCKED v1.0`（2026-12-24 锁定）  
> **适用范围**：PC 版 *Transformers: Fall of Cybertron* `Coalesced.int` 全量 30 份 `.int` 文本表  
> **事实来源**：已全量扫描 `CHS PATCH\work\source_entries.json`（含 `TransContent.int`、`Descriptions.int`、`DLCMaps__TransGame.int`、`UIText.int`、`TransGame.int`、`Subtitles.int`、`Switchboard.int`、`TransGame_PC.int`、`UIText_PC.int` 等）并完成联网核验。  
> **执行铁律**：本表为唯一权威术语来源。凡表内已锁定的专有名词、角色、武器、模式、职业与禁用词，所有翻译与校对 Agent 必须 100% 严格遵守，禁止私自变体或混用。

---

## 一、核心本地化风格规范

### 1.1 整体文风
- **科幻军工基调**：简洁、硬朗、干练、贴合塞伯坦内战末期的悲壮史诗感与重工业机械科幻气质。避免网络热梗、卖萌腔、过度古风或拖沓欧化长句。
- **UI 与 HUD 铁律**：短促精准、符合中文动作射击游戏玩家直觉，严控字数以防按钮/面板溢出。能用 2～4 字表达绝不用 6～8 字。
- **标点与排版**：中文语境使用全角标点（，。！？；：、“”），省略号用 `……`，破折号用 `——`；英文/数字代号（如 `X18`、`A-4`、`V32`、`M1`、`P.O.K.E. 2.0`、`S.O.K.E.`、`C.L.U.T.C.H.`、`E.D.K.`、`Mark-0`）与中文之间可按视觉一致性保留半角空格或紧凑排布（**全项目统一**：型号与中文名之间加一个半角空格，如 `X18 碎屑制造者`、`A-4 脉冲星加农炮`；`T.E.C.H.` 前后不强加多余空格）。

### 1.2 主要角色对白口吻指南
| 角色 | 阵营 | 对白口吻与用词特征 |
| --- | --- | --- |
| **擎天柱 (Optimus Prime)** | 汽车人 | 庄重、克制、坚定、富有领袖胸怀与悲悯感；常用书面感较强的军令与信念句式（如“汽车人，变形出发！”“众志成城”）。 |
| **大黄蜂 (Bumblebee)** | 汽车人 | 干练、机警、热血忠诚；对白简洁。 |
| **铁皮 (Ironhide)** | 汽车人 | 豪爽、老兵气质、硬派直白，战况急迫时果断刚毅。 |
| **爵士 (Jazz)** | 汽车人 | 轻松洒脱、带点美式街头幽默与酷感，但执行任务极度可靠；略带口语化（“嘿”“搞定”“有格调”）。 |
| **飞过山 (Cliffjumper)** | 汽车人 | 急躁好斗、嘴硬心热、鲁莽勇敢，常和爵士斗嘴；短句感叹多。 |
| **感知器 (Perceptor)** | 汽车人 | 严谨理性、科学家腔调、常用技术/数据术语，略显文雅书卷气。 |
| **救护车 (Ratchet)** | 汽车人 | 刀子嘴豆腐心、务实急切、带有战地医官的操心与抱怨感。 |
| **战戟 (Warpath)** | 汽车人 | 亢奋、炮兵豪气、热血好战、语气激昂。 |
| **天火 (Jetfire)** | 汽车人 | 沉稳正直、空军军官气质、可靠顾大局。 |
| **横炮 (Sideswipe)** | 汽车人 | 飒爽自信、行动派、干脆利落。 |
| **钢锁 (Grimlock)** | 机器恐龙 | **狂野粗犷、桀骜不驯、原始霸气**！英文原文常自称 `Me Grimlock`（不称 `I`），译文必须保留其标志性句式：**“我钢锁……”**（如“我钢锁不是笨蛋，我是王！”），多用短句、少用文雅词。 |
| **铁渣 (Slug)** | 机器恐龙 | 脾气暴躁、直来直去、好战粗鲁。 |
| **嚎叫 (Snarl)** | 机器恐龙 | 沉默寡言、阴郁冷硬、言简意赅。 |
| **飞标 (Swoop)** | 机器恐龙 | 相比其他机器恐龙最温和友善、思维清晰、重情重义。 |
| **淤泥 (Sludge)** | 机器恐龙 | 憨厚敦实、略显迟钝、忠诚可靠。 |
| **猛大帅 (Metroplex)** | 泰坦 | 苍茫、厚重、神圣肃穆、极度简洁（“猛大帅响应最后一位领袖的召唤。”）。 |
| **威震天 (Megatron)** | 霸天虎 | 霸气凌厉、傲慢残酷、极具压迫感与统治欲，视弱者为蝼蚁；多用绝对命令句与冷酷宣言。 |
| **红蜘蛛 (Starscream)** | 霸天虎 | 阴险狡诈、野心勃勃、歇斯底里、自命不凡；得意时狂妄张扬，失势时恼羞成怒。 |
| **声波 (Soundwave)** | 霸天虎 | **绝对机械冷静、电报式无感情短句**；常省略主语与虚词（如“铁甲龙处于深度休眠。核心完整度 63%。汇报完毕。”），绝不出现情绪化感叹词。 |
| **震荡波 (Shockwave)** | 霸天虎 | 极度理性冷酷、纯粹逻辑至上；常把情绪视为弱点，高频出现“不合逻辑”“效率”“实验样本”等词。 |
| **袭击 (Onslaught)** | 战车队 | 冷静善谋、军官派头、沉着但对红蜘蛛极度不满。 |
| **吵闹 (Brawl)** | 战车队 | 暴躁易怒、嗜战狂热、只管砸烂一切。 |
| **诈骗 (Swindle)** | 战车队 | 圆滑油腻、满嘴生意经与利益算计、厚颜无耻。 |
| **旋风 (Vortex)** | 战车队 | 阴冷残忍、狂热审讯官气质、喜欢戏弄猎物。 |
| **爆炸 (Blast Off)** | 战车队 | 高傲冷漠、略带矜持与蔑视感。 |
| **混天豹 (Bruticus)** | 战车队合体 | 沉重咆哮、极度简短粗暴、嗜毁灭如狂。 |
| **机器昆虫三人组 (Kickback/Sharpshot/Hardshell)** | 霸天虎/虫族 | 凶残贪婪、带虫群掠食者气质；反冲阴狠狡诈、截杀亢奋怪笑、硬壳沉闷蛮横。 |
| **显像一号 (Teletraan 1)** | 中立 AI | 客观中性的标准计算机播报腔。 |

### 1.3 占位符与控制标签保护红线（脚本强制校验）
以下所有标记**必须与英文原文 100% 原样保留（名称、大小写、数量均不得改动或删除）**：
1. **反引号变量（UE3 / 内部格式）**：
   - `` `n ``、`` `r ``、`` `t ``、`` `p ``、`` `c ``、`` `g ``、`` `i ``、`` `x ``、`` `m ``、`` `b ``、`` `k ``、`` `o ``、`` `u ``
   - `` `q ``（加载提示中的引号转义符，保持原位或按原格式成对保留）
2. **百分号格式符**：`%%`、`%s`、`%i`、`%4d`、`%3.1f`
3. **花括号按钮与富文本参数**：
   - `{c0x00000001}`、`{c0x00000002}`（Demonware 状态模板）
   - `{ButtonA}`、`{ButtonB}`、`{ButtonX}`、`{ButtonY}`、`{ButtonStart}`、`{ButtonBack}`、`{ButtonL1}`、`{ButtonL2}`、`{ButtonL3}`、`{ButtonR1}`、`{ButtonR2}`、`{ButtonR3}`、`{DpadUp}`、`{DpadDown}`、`{DpadLeft}`、`{DpadRight}`、`{LStick}`、`{RStick}`、`{a}`、`{b}`、`{x}`、`{y}`、`{ls}`、`{rs}`、`{lt}`、`{rt}`、`{l3}`、`{r3}`、`{rb}`、`{dup}`
4. **双尖括号按键提示**：`<<Ability0>>`、`<<Ability1>>`、`<<Ascend>>`、`<<Assassinate>>`、`<<Block>>`、`<<Boost>>`、`<<CancelLever>>`、`<<ChangeHandedness>>`、`<<ChooseOption1>>`、`<<ChooseOption2>>`、`<<Confirm>>`、`<<DefensiveEquipment>>`、`<<Descend>>`、`<<Execute>>`、`<<FineAim>>`、`<<Fire>>`、`<<Focus>>`、`<<Grab>>`、`<<InteractCommand1>>`、`<<Jump>>`、`<<Melee>>`、`<<MoveBind0>>`、`<<MoveBind1>>`、`<<NextWeapon>>`、`<<OffensiveEquipment>>`、`<<Pickup>>`、`<<PressJump>>`、`<<PullLever>>`、`<<PullObject>>`、`<<Reload>>`、`<<SkipMatinee>>`、`<<Transform>>`、`<<UseInteract>>`、`<<XButton>>`、`<<aBaseY>>`、`<<aTurn>>`
5. **Scaleform / UE3 HTML 与音频标记**：
   - `<font ...>`、`</font>`、`<b>`、`</b>`、`<Fonts:...>`、`<Styles:...>`、`<SceneData:...>`
   - `[FACE]`、`[/FACE]`、`[FACF]`、`[/FACF]`、`[SCREAM]`（语义高亮/演出标签）
6. **转义换行符**：`\n`、`\r\n`（保留原行内出现位置与数量）
7. **INI 结构红线**：`[Section]` 与 `Key =` 等号左侧严禁翻译、删改或变动大小写。

---

## 二、阵营与核心概念

| 英文 | 统一简体中文译名 | 说明/核验备注 |
| --- | --- | --- |
| TRANSFORMERS: Fall of Cybertron | 变形金刚：塞伯坦的陨落 | 游戏官方标题（简称 `变形金刚：FoC` 或直接用全称） |
| Cybertron | 塞伯坦 | **全项目锁定**（严禁“赛博坦”） |
| Cybertronian | 塞伯坦人 / 塞伯坦（形容词） | 如“塞伯坦重武器”“塞伯坦人” |
| Autobots | 汽车人 | 大陆官方通用（严禁“博派”） |
| Autobot | 汽车人 | 单数语境同左 |
| Decepticons | 霸天虎 | 大陆官方通用（严禁“狂派”） |
| Decepticon | 霸天虎 | 单数语境同左 |
| Dinobots | 机器恐龙 | 大陆官方 G1 通用 |
| Lightning Strike Coalition (Force) | 闪电突击队 | 钢锁等人被改造前的精锐小队（据 TFClub 通行译名） |
| Combaticons | 战车队 | 霸天虎军用载具小队 |
| Insecticons | 机器昆虫 | 霸天虎虫族分支（统一用“机器昆虫”，不混用“机械昆虫”） |
| Seekers / Seeker | 追踪者 | 红蜘蛛率领的空军小队/杂兵巡逻兵 |
| Prime | 领袖 | 仅作尊称/头衔（如 `Prime Mode` 见下方“领袖模式”，`the last Prime` =“最后一位领袖”） |
| Matrix of Leadership / Matrix | 领导模块 | 官方 G1 通用 |
| Primus | 元始天尊 | 塞伯坦造物主（如“天尊在上！”“感谢元始天尊”） |
| Energon | 超能量 | 资源/能量概念通称（语境为实体方块 `Energon Cube` 时译“超能量块”，`Energon Shards` 译“超能量碎片”） |
| Energon Cube | 超能量块 | 恢复生命值的能量方块 |
| Energon Shards | 超能量碎片 | 商店货币/掉落资源 |
| Dark Energon | 暗超能量 | 与 `Energon` 体系保持一致 |
| Space Bridge | 太空桥 | 官方 G1 通用 |
| Teletraan 1 / Teletraan I | 显像一号 | 官方 G1 通用（商店/通信/系统） |
| Cosmic Rust | 宇宙锈疫 | 经典 G1 设定 |
| Destronium / Synthetic Destronium | 合成毁灭素 | 武器升级描述中的虚构元素 |
| Cybertron Defense Network | 塞伯坦防御网络 | 暂停菜单词条 |
| Sky Spy | 天空眼 / 天空侦察机 | G1 经典概念，锁定**天空眼** |
| Spark | 火种 | 变形金刚生命核心（`Head Hunter` 规则文案中的 `dropped sparks`） |
| Optics | 光学镜 / 视觉传感器 | 角色台词自然译为**光学镜**（如 `sore optics` =“光学镜都亮了”） |
| Megacycle | 兆周 | 塞伯坦时间单位 |
| T.E.C.H. | T.E.C.H. | 保留缩写（单人消耗/支援装备总称）；`Assault T.E.C.H.` = **突击 T.E.C.H.**，`Utility T.E.C.H.` = **辅助 T.E.C.H.** |
| Armory Recreator | 军械重构舱 | 成就通知中的武器箱/储物舱 |
| Data-Scan Blueprints | 数据扫描蓝图 | 收集品蓝图 |
| Audio Log | 音频日志 | 收集品语音日志 |
| Dino Mode | 恐龙形态 | 钢锁变身模式 |
| Robot Form | 机器人形态 | 与 `Vehicle Form` 对应 |
| Vehicle Form | 载具形态 | 与 `Robot Form` 对应 |
| Till All Are One | 众志成城 | 变形金刚经典铭言，亦为第 13 章标题 |

---

## 三、地点、舰船与战役章节

### 3.1 地点与舰船
| 英文 | 统一简体中文译名 | 说明/核验备注 |
| --- | --- | --- |
| The Ark / Ark | 方舟号 | 汽车人飞船 |
| The Nemesis / Nemesis | 报应号 | 霸天虎战舰（由铁甲龙改造） |
| Iacon | 铁堡 | 汽车人首都 |
| Iacon East | 铁堡东区 | 第 3 章地点 |
| Iacon Ruins | 铁堡废墟 | 第 10 章地点 |
| Kaon | 卡隆 | 霸天虎主城/要塞 |
| Central Spaceport | 中央太空港 | 第 2 章地点 |
| Sea of Rust | 锈海 | 腐蚀荒漠标志性地标 |
| Undercity Sewers | 地下城排污道 | 第 5 章地点 |
| Hydrax Canyons | 海德拉峡谷 | 第 6 章地点（参考 `Hydrax Plateau` 官方译“海德拉高原”） |
| Road to Kalis | 通往利刃天之路 | 第 7 章地点（`Kalis` 官方通行译“利刃天”） |
| Tyger Pax | 泰戈帕克斯 | 飞过山台词提及的塞伯坦遗迹城市 |
| Autobot Transport | 汽车人运输舰 | 第 8 章地点 |
| Shockwave's Tower | 震荡波之塔 | 第 11 章地点 |
| Insecticon Hives | 机器昆虫巢穴 | 第 12 章地点 |
| Core | 星球核心 | 概念图标题 |
| Orbital | 轨道研究站 | 概念图标题（暗超能量设施） |
| Sentinel Shield Generator | 哨卫护盾发生器 | 第 4 章泰戈帕克斯遗物 |

### 3.2 战役章节名称（Chapter 1–13）
| 章节 | 英文原名 | 统一简体中文译名 | 主角 |
| --- | --- | --- | --- |
| 第 1 章 | The Exodus | 大撤离 | 大黄蜂 |
| 第 2 章 | Defend the Ark | 保卫方舟号 | 擎天柱 |
| 第 3 章 | Metroplex Heeds the Call | 猛大帅响应召唤 | 擎天柱 |
| 第 4 章 | Eye of the Storm | 风暴之眼 | 飞过山 |
| 第 5 章 | Cut and Run | 逃出生天 | 爵士 |
| 第 6 章 | Death from Above | 从天而降 | 旋风 |
| 第 7 章 | Belly of the Beast | 深入虎穴 | 诈骗 |
| 第 8 章 | Combaticons Combine! | 战车队合体！ | 混天豹 |
| 第 9 章 | Megatron Returns | 威震天归来 | 威震天 |
| 第 10 章 | The Final Countdown | 最后倒计时 | 威震天 |
| 第 11 章 | Starscream's Betrayal | 红蜘蛛的背叛 | 红蜘蛛 |
| 第 12 章 | Grimlock Smash | 钢锁重击 | 钢锁 |
| 第 13 章 | Till All Are One | 众志成城 | 擎天柱 / 威震天 |

---

## 四、角色全表（含剧情、标记名、装甲套装与敌方兵种）

### 4.1 汽车人（Autobots）
| 英文 | 统一简体中文译名 | 备注 / 核验依据 |
| --- | --- | --- |
| Optimus Prime | 擎天柱 | 大陆官方通用 |
| Bumblebee | 大黄蜂 | 大陆官方通用 |
| Ironhide | 铁皮 | 大陆官方通用 |
| Jazz | 爵士 | 大陆官方通用 |
| Cliffjumper | 飞过山 | 大陆官方 G1 通用 |
| Sideswipe | 横炮 | 大陆官方 G1 通用 |
| Perceptor | 感知器 | 大陆官方 G1 通用 |
| Ratchet | 救护车 | 大陆官方 G1 通用 |
| Wheeljack | 千斤顶 | 大陆官方 G1 通用 |
| Warpath | 战戟 | 大陆官方 G1 通用 |
| Jetfire | 天火 | 大陆官方 G1 通用 |
| Air Raid | 空袭 | 飞行太保成员，装甲套装名 |
| Silverbolt | 银剑 | 飞行太保队长，装甲套装名 |
| Scattershot | 激光炮 | 神风队队长，装甲套装/标记名 |
| Ultra Magnus | 通天晓 | 官方 G1 通用，装甲套装名 |
| Hound | 探长 | 官方 G1 通用，装甲套装名 |
| Zeta Prime | 竞天择 | IDW/塞伯坦游戏官方译名 |
| Arcee | 阿尔茜 | 可解锁角色（通关汽车人战役） |
| Metroplex | 猛大帅 | 汽车人巨型泰坦城市金刚 |
| Omega Supreme | 大力金刚 | 震荡波/感知器台词提及 |

### 4.2 机器恐龙（Dinobots）
> **关键核验锁死**：经查证大陆 G1 经典官方设定与维基百科，**Snarl（剑龙）= 嚎叫**，**Swoop（翼龙）= 飞标**。原 `CHS_LOCALIZATION_PLAN.md` 初稿中两者对调有误，现已更正锁定！

| 英文 | 恐龙形态 | 统一简体中文译名 | 备注 / 核验依据 |
| --- | --- | --- | --- |
| Grimlock | 暴龙 | 钢锁 | 机器恐龙队长 |
| Slug *(原 G1: Slag)* | 三角龙 | 铁渣 | 孩之宝 2010 年后改名 `Slug`（本作字幕/对话均使用 `Slug`） |
| Sludge | 雷龙 | 淤泥 | 机器恐龙成员 |
| **Snarl** | **剑龙** | **嚎叫** | **严禁与飞标对调！**（维基/大陆 G1 确认） |
| **Swoop** | **翼龙** | **飞标** | **严禁与嚎叫对调！**（维基/大陆 G1 确认） |

### 4.3 霸天虎（Decepticons）
| 英文 | 统一简体中文译名 | 备注 / 核验依据 |
| --- | --- | --- |
| Megatron | 威震天 | 大陆官方通用 |
| Starscream | 红蜘蛛 | 大陆官方通用 |
| Soundwave | 声波 | 大陆官方通用 |
| Shockwave | 震荡波 | 大陆官方通用 |
| Thundercracker | 惊天雷 | 红蜘蛛副官（台词提及一次） |
| Slipstream | 滑流 | 可解锁角色（通关霸天虎战役），红蜘蛛女性克隆体 |
| Rumble | 轰隆隆 | 声波磁带金刚（本作中实际出场并有 `WL_DX_RUMBLE` 语音） |
| Frenzy | 迷乱 | 声波磁带金刚（操作提示 `Eject Frenzy`） |
| Laserbeak | 激光鸟 | 声波磁带金刚（源码中偶拼作 `Lazerbeak`） |
| Barricade | 路障 | 加载提示与标记名 |
| Breakdown | 打击 | 飞虎队成员，装甲套装名 |
| Dead End / Deadend | 封锁 | 飞虎队成员，装甲套装/标记名 |
| Drag Strip / Dragstrip | 抢劫 | 飞虎队成员，装甲套装名 |
| Quake | 震颤 | 霸天虎坦克兵，装甲套装名 |
| Demolishor / Demolisher | 毁灭者 | **刻意避开职业名“破坏者”**；采用《超能量体》官方译名“毁灭者” |
| Trypticon | 铁甲龙 | 霸天虎巨型城市金刚（后改造成报应号） |

### 4.4 战车队与混天豹（Combaticons / Bruticus）
| 英文 | 统一简体中文译名 | 职能 / 合体部位 |
| --- | --- | --- |
| Onslaught | 袭击 | 战车队队长 / 躯干 |
| Brawl | 吵闹 | 重火力 / 左腿 |
| Swindle | 诈骗 | 军需官 / 右腿 |
| Vortex | 旋风 | 审讯官 / 左臂 |
| Blast Off / Blastoff | 爆炸 | 航天突击 / 右臂 |
| Bruticus | 混天豹 | 战车队合体金刚 |

### 4.5 机器昆虫（Insecticons）
| 英文 | 统一简体中文译名 | 备注 / 对应 G1 |
| --- | --- | --- |
| Kickback | 反冲 | 蝗虫形态（G1 同名） |
| Sharpshot | 截杀 | 锹形虫形态（G1 对应 `Shrapnel` 弹片；本游戏使用官方新名 `Sharpshot`） |
| Hardshell | 硬壳 | 独角仙形态（G1 对应 `Bombshell` 炸弹；本游戏使用官方新名 `Hardshell`） |

### 4.6 敌方 AI 兵种与单位（`AICharacterNames`）
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| Bruiser / BruiserBug | 蛮牛虫 / 猛击者 | 机器昆虫重型单位，锁定**蛮牛虫** |
| Spitter | 喷吐虫 | 机器昆虫远程毒液单位 |
| Swarmer / SwarmerLite | 虫群兵 | 机器昆虫小型集群单位 |
| Enforcer | 执法兵 | 汽车人精英单位 |
| Flyer | 飞行兵 | 空中杂兵 |
| Guardian | 守卫者 | 霸天虎扫描变形重甲敌人 |
| Leaper | 跃击者 | 霸天虎冲锋突击单位 |
| Marauder | 掠夺者 | 霸天虎精英单位 |
| Rocket Trooper | 火箭兵 | 重武器杂兵 |
| Shotgunner | 霰弹兵 | 近战散弹杂兵 |
| Skirmisher | 游击兵 | 机动杂兵 |
| Sniper | 狙击手 | 远程狙击单位 |
| Soldier | 士兵 | 基础步兵（与多人职业“破坏者”严格区分） |
| Scrapper | 拾荒兵 | 基础杂兵 |
| Heavy Gunner | 重机枪手 | 压制型重兵 |
| Sharpshooter | 神射手 | 精英精准兵 |
| Titan (AI) | 泰坦 | 自带护盾无人机的重甲敌人 |
| Explosive Drone | 自爆无人机 | 无人机 |
| Attack Drone | 攻击无人机 | 无人机 |
| Support Drone / Shield Drone | 护盾无人机 | 为泰坦提供无敌护盾 |
| Sentry | 哨戒炮 | 部署型自动炮台 |

---

## 五、多人职业、技能、连杀奖励与强化

### 5.1 四大职业（全项目唯一锁定）
> 注：游戏内部节名残留了前作 WFC 的类名（`Scout` / `Leader` / `Soldier` / `Scientist`），对外显示名已改为 FOC 四大职业。

| 内部类名 | 英文显示名 | 统一简体中文译名 | 载具 |
| --- | --- | --- | --- |
| `Scout` | Infiltrator | **侦察兵** | 跑车 |
| `Leader` | Destroyer | **破坏者** | 卡车 |
| `Scientist` | Scientist | **科学家** | 喷气机 |
| `Soldier` | Titan | **泰坦** | 坦克 |

### 5.2 主动技能（Abilities）
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| Cloak / Cloaking | 隐身 | 光学隐蔽 |
| Disguise | 伪装 | 伪装为敌方阵营 |
| Dash | 冲刺 | 快速闪避位移 |
| Sprint | 疾跑 | 高速奔跑 |
| Mark Target | 标记目标 | 电磁脉冲削弱护甲并显形 |
| Heal Beam | 治疗光束 | 治疗队友 |
| Battle Sentry | 战斗哨戒炮 | 自动射击炮台 |
| Hover / Hover Slam | 悬停重击 | 空中悬停并砸地（UI 简称“悬停”） |
| Diffraction Barrier / Barrier | 衍射屏障 | 单向透射能量盾 |
| Flak Shield | 高爆防盾 | 手持护盾 |
| Shockwave | 震荡波（技能） | 击退周围敌人并造成伤害 |
| Whirlwind | 旋风斩 | 旋转近战攻击 |
| Ground Pound | 撼地重击 | 砸击地面 |
| Sonic Pain Wave | 声波震荡 | 直线连续爆破（战役/混天豹技能） |
| Airstrike | 空袭 | 战役章节技能 |
| Grapple Hook | 抓钩 | 爵士战役章节技能 |

### 5.3 连杀奖励 / 战备（Killstreaks）与强化（Skills/Perks）
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| P.O.K.E. 2.0 | P.O.K.E. 2.0 | 全名 *Punch of Kill Everything*（“灭世重拳 2.0”）；HUD 保持缩写 |
| Punch of Kill Everything | 灭世重拳 | 仅加载屏科普文案中解释原名 |
| Intercooler | 中冷器 | 加速技能冷却与移动速度 |
| Energon Recharger | 超能量充能器 | 暂时大幅增强生命回复 |
| Ultra-Power Core | 超能核心 | 弹药补给与 50% 护甲增益信标 |
| Dimensional Decimator | 次元湮灭弹 | 重力炸弹，撕裂时空并晕眩大型敌人 |
| C.L.U.T.C.H. | C.L.U.T.C.H. | 攻击无人机（缩写保留） |
| Mark-0 Orbital Beacon | Mark-0 轨道信标 | 标记附近敌人并削弱护甲 |
| Orbital Beacon 2.0 | 轨道信标 2.0 | 强化版轨道信标 |
| Nucleon Shock Cannon | 核子震荡炮 | 可操控火箭炮塔 |
| Thermo Mine Payload | 热能地雷载荷 | 部署追踪热能地雷 |
| Increase Damage | 伤害提升 | 连杀增益 |
| Reinforcement Disruption | 增援干扰 | 延长敌方重生时间 |
| Health Matrix 2.0 | 生命矩阵 2.0 | 连杀增益 |
| Blaster Amplifier | 爆能增幅器 | 额外携带两个弹匣 |
| Short Fuse | 短引信 | 手雷命中后迅速引爆 |
| EMP Intercooler | EMP 中冷器 | 加快手雷恢复速度 |
| Speed Redirector | 速度重定向器 | 命中后提升移动速度 |
| Grenade Dispenser | 手雷补给器 | 弹药信标为队友生成手雷 |
| Sharp Shot | 精准射击 | 降低全部武器散布 |
| Rust Sentry | 锈蚀哨戒炮 | 哨戒炮附带减速光束 |
| Power Core | 能量核心 | 提升哨戒炮伤害 |
| Resource Recycler | 资源回收器 | 哨戒炮未受损时不消耗资源 |
| Ammo Dispenser | 弹药配发器 | 交互显像一号商店时补满弹药 |
| Cheap Shot | 低价采购 | 武器及升级费用降低 25% |

### 5.4 升级模式交互设施（`UIText.int` & `DLCMaps__TransGame.int`）
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| Assault Sentry | 突击哨戒炮 | 机枪炮台 |
| Napalm Sentry | 凝固汽油哨戒炮 | 火焰炮台 |
| Repair Sentry | 维修哨戒炮 | 治疗炮台 |
| Rocket Sentry | 火箭哨戒炮 | 火箭炮台 |
| Ion Sentry | 离子哨戒炮 | DLC 地图机关 |
| Heavy Ion Turret | 重型离子炮塔 | DLC 地图机关 |
| Laser Defense Grid | 激光防御网 | DLC 地图机关 |
| Floodgate / Circuit Breaker | 泄洪闸 / 断路器 | DLC 地图机关 |
| Debuff Bot | 削弱机器人 | 科技机器人 |
| Resource Bot | 资源机器人 | 科技机器人 |
| Revive Bot | 救援机器人 | 科技机器人 |
| Shield Bot | 护盾机器人 | 科技机器人 |

---

## 六、游戏模式与匹配列表

| 英文 | 统一简体中文译名 | 备注 / 锁死规则 |
| --- | --- | --- |
| **Escalation** | **升级模式** | **全游戏唯一锁死！** 严禁混用“生存模式”“持久战” |
| Deathmatch | 死斗模式 | FFA 个人战 |
| Team Deathmatch | 团队死斗 | TDM |
| Power Struggle | 动力争夺 | KOTH 风格据点模式（注：避免直译“权力争夺”） |
| Conquest | 征服模式 | 占点控制模式 |
| Capture the Flag (Code of Power) | 夺旗模式 | CTF（`CodeOfPower` 内部键） |
| Head Hunter | 猎头模式 | 收集火种/头颅得分 |
| Countdown | 倒计时模式 | 内部残留/拓展模式名 |
| Solo Campaign | 单人战役 | 剧情模式 |
| Co-op Campaign / Cooperative | 合作战役 | 合作模式（简称“合作”） |
| Competitive Co-op | 竞技合作 | 积分竞技合作 |
| Prime Mode | 领袖模式 | 全职业满级后的转生系统 |

---

## 七、地图全表（基础多人、升级模式、DLC 与在线状态）

### 7.1 `DLCMaps__TransGame.int` 实装 DLC 地图
| 内部地图名 | 英文 | 统一简体中文译名 | 类型 |
| --- | --- | --- | --- |
| `MP_KON_Fortress` | Fortress | 要塞 | PVP |
| `MP_ORB_Havoc` | Havoc | 浩劫 | PVP |
| `MP_ESC_Tranquillity` | Forsaken | 遗弃之地 | 升级模式 |
| `MP_ESC_District` | District | 封锁区 | 升级模式 |

### 7.2 `DemonwareRichPresence` 全部地图名（基础 + 升级 + 预留 DLC）
| 键名 | 英文 | 统一简体中文译名 |
| --- | --- | --- |
| `DWPR_ARRAY` | Array | 阵列 |
| `DWPR_BOWELS` | Bowels | 地底深处 |
| `DWPR_CONVOY` | Convoy | 运输车队 |
| `DWPR_LAUNCH` | Launch | 发射井 |
| `DWPR_TEMPEST` | Tempest | 暴风 |
| `DWPR_DISSECT` | Spire | 尖塔 |
| `DWPR_FORSAKEN` | Abandoned | 废弃站 |
| `DWPR_DESOLATION` | Desolation | 荒芜之地 |
| `DWPR_CORROSION` | Corrosion | 腐蚀带 |
| `DWPR_SEWERS` | Sewers | 排污道 |
| `DWPR_ARK` | Oblivion | 遗忘之地 |
| `DWPR_GLADIATOR` | Ignition | 点火区 |
| `DWPR_TEMPLE` | Ancients | 古迹 |
| `DWPR_IACON` | Downfall | 沦陷铁堡 |
| `DWPR_SEED` | Seed | 火种库 |
| `DWPR_BERTH` | Berth | 泊位 |
| `DWPR_COMPLEX` | Complex | 综合体 |
| `DWPR_RUST` | Rust | 锈蚀区 |
| `DWPR_HOPE` | Broken Hope | 希望残骸 |
| `DWPR_REMNANT` | Remnant | 残迹 |
| `DWPR_ORBITAL` | Orbital | 轨道站 |
| `DWPR_STREETS` | Streets | 街巷 |
| `DWPR_GORGE` | Gorge | 峡谷 |
| `DWPR_GATE` | Omega Gate | 欧米茄之门 |
| `DWPR_MOLTEN` | Molten | 熔岩带 |
| `DWPR_DLCMAP05` | Metropolis | 都会区 |
| `DWPR_DLCMAP06` | Pulse | 脉冲站 |
| `DWPR_DLCMAP07` | Horizon | 地平线 |
| `DWPR_DLCMAP08` | Surge | 涌动 |
| `DWPR_DLCMAP09` | Turmoil | 动乱 |
| `DWPR_DLCMAP10` | Impact | 冲击点 |
| `DWPR_DLCMAP11` | Void | 虚空 |
| `DWPR_DLCMAP12` | Pressure | 高压区 |
| `DWPR_DLCMAP13` | Beacon | 信标塔 |
| `DWPR_DLCMAP14` | Badlands | 荒原 |
| `DWPR_DLCMAP15` | Desolation | 荒芜之地 |
| `DWPR_DLCMAP16` | Exodus | 撤离港 |
| `DWPR_DLCMAP17` | Unobtanium | 难得素矿区 |
| `DWPR_DLCMAP18` | Fusion | 聚变厂 |
| `DWPR_DLCMAP19` | Sector | 战区 |
| `DWPR_DLCMAP20` | Fragment | 碎片带 |
| `DWPR_DLCMAP21` | Static | 静电区 |
| `DWPR_DLCMAP22` | Citadel | 堡垒 |

---

## 八、武器、重武器、载具武器、手雷、装备与武器升级

### 8.1 主武器（Primary Weapons）
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| E.D.K. Techvolt | E.D.K. 科技伏特枪 | 电弧连锁光束 |
| Nucleon Charge Rifle | 核子充能步枪 | 10 倍镜蓄力狙击 |
| Neutron Assault Rifle | 中子突击步枪 | 自动步枪 |
| Path Blaster | 开路者手枪 | 重型自动手枪 |
| Photon Burst Rifle | 光子点射步枪 | 三连发 5 倍镜步枪 |
| Scatter Blaster | 散射爆能枪 | 全自动霰弹枪 |
| Riot Cannon | 镇暴加农炮 | 聚变火箭炮 |
| Subsonic Repeater | 亚音速连发枪 | 高射速冲锋枪 |
| Electro Bolter | 电击弩枪 | G1/预购复古武器 |
| Throwback Blaster | 复古爆能枪 | 经典粉色激光手枪 |
| Orbital Pistol | 轨道手枪 | 标记破甲手枪 |
| Null Ray | 虚空射线 | 红蜘蛛经典狙击（交互武器包） |

### 8.2 重武器（Heavy Weapons）
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| Gear Shredder | 齿轮粉碎者 | 弹射锯片发射器 |
| X18 Scrapmaker | X18 碎屑制造者 | 加特林多管重机枪（`X12` 同规译 **X12 碎屑制造者**） |
| V32.Cybr Corrupt@r | V32 赛博病毒枪 | 病毒劫持武器 |
| Energon Harvester | 超能量收割者 | 吸血近战霰弹枪 |
| A-4 Pulsar Cannon | A-4 脉冲星加农炮 | 可手动引爆等离子炮 |
| Thermo Rocket Cannon | 热能火箭加农炮 | 追踪火箭炮 |
| Chaos-Rift Combustor | 混沌裂隙燃烧炮 | 集束炸弹发射器 |
| Sling Shock | 闪电链球 | 电磁绊索束缚武器 |
| Corrosive Slime Cannon | 腐蚀黏液加农炮 | 范围减速毒液炮 |
| Glass Gas Cannon | 玻璃瓦斯加农炮 | G1 复古极性干扰炮 |
| S.O.K.E. | S.O.K.E. | 双持重机枪原型代号（保留缩写） |
| Plasma Cannon | 等离子加农炮 | 重武器 |
| Energon Repair Ray | 超能量修复射线 | 治疗/伤害光束 |
| Moleculon Fuse | 分子引信 | 战役重武器/工具 |

### 8.3 载具武器、近战与手雷
| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| Mega-Concussion Cannon | 超级震荡加农炮 | 坦克主炮 |
| Thermo Burst Rockets | 热能爆裂火箭 | 载具追踪火箭 |
| Eclipse Rockets | 日蚀火箭 | 载具火箭 |
| M1 Tachyon Repeater | M1 快子连发炮 | 载具机枪 |
| Heavy Neutron Gun | 重型中子炮 | 战机重机枪 |
| Thermo Moleculon Bomb | 热能分子炸弹 | 战机迫击炮 |
| Distortion Rockets | 扭曲火箭 | 诈骗专属 |
| Auto-Neutron Turret | 自动中子炮塔 | 诈骗控制炮塔 |
| Fire Breath | 烈焰吐息 | 钢锁喷火 |
| Ion Blade | 离子刃 | 近战附件 |
| Flak Grenades | 高爆破片手雷 | 破片雷 |
| Proximity Sensors | 感应传感器 | 侦测装置 |
| Thermo Mines | 热能地雷 | 追踪地雷 |
| Land Mines | 地雷 | 固定雷 |
| Corrosion Grenades | 腐蚀手雷 | 毒雾雷 |
| Energon Grenades / Energon Heal Grenades | 超能量治疗手雷 | 范围回血手雷 |
| EMP Grenades / EMP Flashbangs | EMP 震爆手雷 | 致盲扰乱手雷 |

### 8.4 武器升级插件（Weapon Upgrades）
| 英文 | 统一简体中文译名 |
| --- | --- |
| Amplifier Pak | 增容弹包 |
| Ion Cartridge | 离子弹匣 |
| Ion Cartridge Booster | 离子弹匣增幅器 |
| Hyper Interlink | 超速联链 |
| Transwarp Ballistics | 跨曲率弹道 |
| Cyberthermic Frag | 赛博热能破片 |
| Tachyon Transmitter | 快子发射器 |
| Omega Pulse Charge | 欧米茄脉冲充能 |
| P.O.K.E. Beta | P.O.K.E. Beta（测试版） |
| Quantum Stabilizer | 量子稳定器 |
| Sonic Blast | 音爆加速 |
| Fireblast | 烈焰冲击 |
| Cyber Optics | 赛博光学瞄具 |
| Lights Out | 熄灯绝杀 |
| Turbo Booster | 涡轮增压器 |
| Thunder Bolter | 雷霆射手 |
| Magma Dampener | 熔岩阻尼器 |
| Dominator | 主宰者 |
| Deadeye | 神枪手 |
| Chaos Fuse | 混沌引信 |
| Energon Stinger | 超能量毒刺 |
| Orbital Trace Hack | 轨道追踪入侵 |
| Cosmic Rust Disperser | 宇宙锈疫扩散器 |
| Corrosion Accelerant | 腐蚀加速剂 |
| The Gambler | 赌徒 |
| Photon Accelerator | 光子加速器 |
| Cyber Tactical Scope | 赛博战术瞄具 |
| Dropshot | 瞬发启动 |
| Energon Rush | 超能量疾行 |
| Planet Buster | 行星破坏弹 |
| Energo-Cell Conductor | 超能电池导体 |
| Zero-G Casing | 零重力弹壳 |
| Anti-Thermo Suppressor | 反热能抑制器 |
| Torque Ripper | 扭矩撕裂者 |
| Trick Shot | 折射追踪 |
| Reaper | 收割者 |
| R-Infinity Finder | R-无限测距仪 |

---

## 九、装甲部件名、贴花套装与 DLC 说明

### 9.1 装甲部件系列名（`TnDataProvider_Part`）
| 英文 | 统一简体中文译名 | 对应套装/备注 |
| --- | --- | --- |
| Recon / Saboteur / Rogue / Assassin / Ghost / Scrapper / Slayer / Roadside | 侦察 / 破坏分子 / 游侠 / 刺客 / 幽灵 / 拆解者 / 屠戮者 / 路霸 | 侦察兵 |
| Eliminator / Predator / Creeper / Fire Breather / Elite | 终结者 / 掠食者 / 潜行虫 / 喷火龙 / 精英 | 侦察兵散件头雕 |
| Protector / Vanguard / Guardian / Skymaster / Defender / Wingman / Arclight / Buzz / Stinger / Jurassic | 守护者 / 先锋 / 卫士 / 天空大师 / 防御者 / 僚机 / 弧光 / 嗡鸣 / 刺针 / 侏罗纪 | 科学家 |
| Hunter / Pest / Tyrant | 猎手 / 害虫 / 暴君 | 科学家散件头雕 |
| Harbinger / Mercenary / Commando / Warmonger / Battle Seeker / Road Brawler / Striker / Throwback / Convoy / Gladiator / Stampede | 先驱 / 佣兵 / 突击队 / 好战者 / 战斗追寻者 / 道路斗士 / 打击者 / 复古 / 擎天 / 角斗士 / 奔雷 | 破坏者 |
| Rampage / Parasite / Omega | 狂暴 / 寄生虫 / 欧米茄 | 破坏者散件头雕 |
| Gunner / Tanker / Obliterator / Wrecker / Bruiser / Annihilator / Steel Crusher / Beetle / Berserker | 炮手 / 坦克手 / 歼灭者 / 粉碎者 / 猛击者 / 灭绝者 / 钢铁碾压者 / 甲虫 / 狂战士 | 泰坦 |
| Beast / Crawler / Warlord | 野兽 / 爬行者 / 军阀 | 泰坦散件头雕 |

### 9.2 贴花套装（`DecalSet`）
| 英文 | 统一简体中文译名 | 来源/备注 |
| --- | --- | --- |
| Targetmasters | 目标战士 | G1 官方译名 |
| Lightning Strikeforce | 闪电突击队 | 钢锁旧部 |
| Warchargers | 战锋队 | 军工科幻意译 |
| Astro Squad | 宇宙小队 | G1 微型战士 |
| Protectobots | 机器卫兵 | G1 官方译名 |
| Energo Squad | 超能小队 | 意译 |
| Battle Squad | 战斗小队 | G1 微型战士 |
| Lazer Rods | 激光战车队 | G1 经典子系列意译 |

### 9.3 DLC 内容说明
- `Coalesced.int` 内仅包含泛型标签 `DLC`（译为 **DLC**）与 `Buy DLC`（译为 **购买 DLC**），以及 `DLCMaps__TransGame.int` 中的 4 张实装地图（**要塞 / 浩劫 / 遗弃之地 / 封锁区**）。
- Steam 外部商店扩展包名（`Multiplayer Havoc Pack`、`Dinobot Destructor Pack`、`Massive Fury Pack`）未出现在本地化文本内，如后续文档提及可统一译为：**多人浩劫包**、**机器恐龙毁灭包**、**狂暴怒火包**。

---

## 十、高频通用 UI 与联机术语

| 英文 | 统一简体中文译名 | 说明 |
| --- | --- | --- |
| Connecting... | 连接中…… | 精简 |
| Communicating with Teletraan 1... | 正在与显像一号通信…… | 匹配/云存档 |
| Host Migration | 房主迁移中 | 联机提示 |
| Searching for Game... | 正在搜索对局…… | 匹配 |
| Matchmaking | 匹配对局 | 大厅 |
| Public Match / Private Match | 公开比赛 / 私人比赛 | 菜单 |
| Loadout / Configure Loadout | 装备配置 / 配置装备 | 多人自定义 |
| Upgrade Weapon | 升级武器 | 商店 |
| Respawn | 重生 | 统一 |
| Checkpoint | 检查点 | 剧情 |
| Join Game / Deny Request / Accept Request | 加入游戏 / 拒绝请求 / 接受请求 | 好友 |
| Audio Logs / Blueprints | 音频日志 / 蓝图 | 收藏 |
| Concept Art / Movies / Credits | 概念图 / 动画 / 制作人员名单 | 额外内容 |
| Change Form | 变形 | 按键提示（精简利落） |
| Fine Aim | 精确瞄准 | 控制 |
| Veto Map | 否决地图 | 大厅投票 |
| Offline | 离线 / 掉线 | 死亡提示 `Offline` 译“已离线”，网络状态译“离线” |
| FriendlyName: Destroyed | 已被摧毁 | 结算/死亡提示 |
| Subtitles | 字幕 | 设置 |
| VSync | 垂直同步 | 设置 |
| Safe Frame | 安全框 | 显示设置 |

---

## 禁用混用表

> 本表供自动化校验脚本解析，**所有“禁用词”均为全项目全局禁用字符串**（不得出现在任何简体中文译文中）。注：由于“嚎叫”与“飞标”均属于正确译名（分别对应 `Snarl` 与 `Swoop`），故不放入全局禁用词列，而由人工/角色专项脚本按英文键核查不得对调。

| 正确译名 | 禁用词（逗号分隔） | 说明 |
| --- | --- | --- |
| 塞伯坦 | 赛博坦,赛伯坦,塞博坦 | 官方游戏标题《变形金刚：塞伯坦的陨落》，全局唯一锁定“塞伯坦” |
| 汽车人 | 博派 | 大陆官方统一译名 |
| 霸天虎 | 狂派 | 大陆官方统一译名 |
| 擎天柱 | 柯博文,柯柏文,铁牛,无敌铁牛 | 大陆官方统一译名 |
| 威震天 | 麦加登,密卡登 | 大陆官方统一译名 |
| 红蜘蛛 | 天王星,史达斯克林 | 大陆官方统一译名 |
| 声波 | 音波 | 大陆官方统一译名 |
| 震荡波 | 震波 | 大陆官方统一译名 |
| 飞过山 | 跳崖者,克里夫,克利夫 | 大陆官方 G1 统一译名 |
| 铁堡 | 艾阿肯,雅贡,铁城 | 官方统一译名 |
| 显像一号 | 显像管,泰勒特兰,特莱创,显像1号 | 官方 G1 统一译名 |
| 升级模式 | 生存模式,持久战,波次模式 | Escalation 全游戏唯一锁定“升级模式” |
| 混天豹 | 布鲁提克斯,野蛮人 | 战车队合体金刚大陆官方译名 |
| 战车队 | 战斗派,康巴提康 | 大陆官方 G1 统一译名 |
| 机器昆虫 | 机械昆虫,昆虫派 | 全局统一“机器昆虫” |
| 猛大帅 | 大猛,大都市,麦特罗普雷斯 | 大陆官方 G1 统一译名 |
| 铁甲龙 | 铁甲金刚,暴龙兽,特里普提康 | 大陆官方 G1 统一译名 |
| 钢锁 | 格林洛克,钢铁锁 | 大陆官方 G1 统一译名 |
| 铁渣 | 斯拉格,史拉格 | 大陆官方 G1 统一译名（对应本作 Slug） |
| 淤泥 | 斯拉奇,史拉吉 | 大陆官方 G1 统一译名 |
| 嚎叫 | 斯纳尔,史纳尔 | Snarl（剑龙）大陆官方译名；严禁与飞标（Swoop）对调 |
| 飞标 | 飞镖,斯伍普,思歪普 | Swoop（翼龙）大陆官方译名；严禁与嚎叫（Snarl）对调 |
| 破坏者 | 领袖兵,领导者职业 | Destroyer 多人职业唯一锁定“破坏者”（注：Demolishor 译为“毁灭者”避免撞名） |
| 侦察兵 | 潜行者,斥候兵 | Infiltrator 多人职业唯一锁定“侦察兵” |
| 众志成城 | 直到合而为一,万众归心前 | 经典铭言及第 13 章标题统一锁定 |
| 锈海 | 铁锈之海,锈蚀海洋 | 官方通行译名 |

---

## 十一、关键核验来源与决策日志

| 词条 | 核验结论 | 依据 / 来源 |
| --- | --- | --- |
| `Snarl` (剑龙) / `Swoop` (翼龙) | **Snarl = 嚎叫，Swoop = 飞标**（修正原规划文档中两者对调的错误） | 中文维基百科“机器恐龙”条目、G1 大陆经典译名共识（`youtube.com` / 百科核验均一致） |
| `Slug` / `Slag` (三角龙) | 译为 **铁渣** | `source_entries.json` 全文出现 27 次 `Slug`、0 次 `Slag`（孩之宝后期改名），大陆官方译名仍为**铁渣** |
| `Cybertron` | 锁定 **塞伯坦** | 官方标题《变形金刚：塞伯坦的陨落》，禁止“赛博坦” |
| `Combaticons` / `Bruticus` | **战车队 / 混天豹**（袭击/吵闹/诈骗/旋风/爆炸） | 中文维基百科“战车队”及 TF Wiki 共识 |
| `Insecticons` | **反冲 (Kickback) / 截杀 (Sharpshot) / 硬壳 (Hardshell)** | 萌娘百科 & 中文维基/TF Wiki 确认 FOC 正式用名（区别于 G1 弹片/炸弹） |
| `Breakdown` / `Dead End` / `Drag Strip` | **打击 / 封锁 / 抢劫** | 中文维基百科“飞虎队”条目 |
| `Zeta Prime` | **竞天择** | IDW 漫画与塞伯坦系列中文官方通行译名 |
| `Scattershot` / `Air Raid` / `Silverbolt` | **激光炮 / 空袭 / 银剑** | G1 上译及官方通行译名 |
| `Slipstream` / `Quake` | **滑流 / 震颤** | 变形金刚官方世代系列 / 动画中文译名 |
| `Demolishor` / `Demolisher` | **毁灭者** | 采用官方《超能量体》译名，避免与多人职业 **破坏者 (Destroyer)** 冲突 |
| `Rumble` / `Frenzy` | **轰隆隆 / 迷乱** | G1 经典官方译名（`source_entries.json` 中 Rumble 实际发声出场，Frenzy 为声波技能提示） |
| `Lightning Strike Coalition` | **闪电突击队** | TFClub 中文变形金刚资料库通行译名 |
| `Sea of Rust` / `Hydrax` / `Kalis` / `Tyger Pax` | **锈海 / 海德拉峡谷 / 利刃天 / 泰戈帕克斯** | 萌娘百科、TFClub、官方小说与电影前传通行译名 |
| `Targetmasters` / `Protectobots` | **目标战士 / 机器卫兵** | G1 大陆官方译名 |
| `P.O.K.E. 2.0` / `S.O.K.E.` | 保留缩写 | `TransGame.int` 加载屏提示确认 `P.O.K.E.` = *Punch of Kill Everything*；`S.O.K.E.` 无官方展开式，按原型武器代号保留 |
| `Escalation` / `Destroyer` | **升级模式 / 破坏者** | 中文 TF:FOC 攻略社区通行共识，全项目唯一锁定 |
