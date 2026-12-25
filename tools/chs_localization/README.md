# TFOC Chinese Localization Toolchain

本目录收录了《变形金刚：赛博坦陨落》简体中文汉化补丁的**脚本工具链、规划文档与术语表**（不含任何游戏原始资源文件或字体二进制文件）。

## 内容说明

- `CHS_LOCALIZATION_PLAN.md` — 汉化方案设计、格式分析与执行记录
- `GLOSSARY.md` — 变形金刚专有名词与角色/武器/地图中英文术语表
- `scripts/` — Python 工具脚本：
  - `coalesced_codec.py` — UE3 `Coalesced.int` 61 字节滚动 XOR 加密/解密器（ASCII 与 UTF-16LE 低字节规则已验证）
  - `extract_int_entries.py` — 从用户自备的原版 `Coalesced.int` 提取词条
  - `split_shards.py` — 翻译任务分片工具
  - `validate_translation.py` — 译文占位符与格式一致性校验
  - `build_coalesced.py` / `make_poc_coalesced.py` — 重打包 `Coalesced.int`
  - `build_gfx_fonts.py` — 构建 GFx 中文字体包（需自备开源字体）
  - `patch_startup_int.py` — 修补 `Startup_int.xxx` 与字幕缩放参数
  - `backup_orig.py` / `live_verify*.py` — 备份与实机校验辅助脚本

## 字体依赖

字体资源构建需自行获取 [更纱黑体（Sarasa Gothic）](https://github.com/be5invis/Sarasa-Gothic)（SIL Open Font License 1.1），如 `SarasaUiSC-Regular.ttf` / `SarasaUiSC-SemiBold.ttf` / `SarasaUiSC-Bold.ttf`。本仓库不附带字体文件或已打包的游戏 `.xxx` / `.int` 资源。
