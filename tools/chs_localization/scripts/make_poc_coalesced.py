"""Create M1 POC translation shard (main menu + first subtitles) and build Coalesced.int."""

import json
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from build_coalesced import build

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
SRC_JSON = os.path.join(CHS_ROOT, "work", "source_entries.json")
POC_SHARD = os.path.join(CHS_ROOT, "work", "poc_shard.json")
POC_OUT = os.path.join(CHS_ROOT, "work", "Coalesced_poc.int")

POC_MAP = {
    ("UIText.int", "MainMenu", "Campaign"): "战役模式",
    ("UIText.int", "MainMenu", "CampaignDesc"): "单人体验塞伯坦之战。",
    ("UIText.int", "MainMenu", "Multiplayer"): "多人模式",
    ("UIText.int", "MainMenu", "MultiplayerDesc"): "升级角色、解锁新能力并自定义外观。",
    ("UIText.int", "MainMenu", "Escalation"): "升级模式",
    ("UIText.int", "MainMenu", "EscalationDesc"): "与好友携手抵御一波波敌军。",
    ("UIText.int", "MainMenu", "Extras"): "附加内容",
    ("UIText.int", "MainMenu", "ExtrasDesc"): "查看影片、音频日志与制作人员名单",
    ("UIText.int", "MainMenu", "ExitGame"): "退出游戏",
    ("UIText.int", "MainMenu", "ExitDesc"): "退出《变形金刚：塞伯坦的陨落》。",
    ("UIText.int", "MainMenu", "LoadSavedCheckpoint"): "继续游戏",
    ("UIText.int", "MainMenu", "ContinueDesc"): "继续战役",
    ("UIText.int", "MainMenu", "MissionSelect"): "选择章节",
    ("UIText.int", "MainMenu", "MissionDesc"): "打开章节选择器。",
    ("UIText.int", "MainMenu", "SettingsDesc"): "调整画面、音频与控制选项。",
    ("UIText.int", "MainMenu", "PressStart"): "按 {ButtonStart}",
    ("UIText.int", "MainMenu", "OptimizerTitle"): "画面优化",
    ("UIText.int", "MainMenu", "OptimizerWelcome"): "欢迎来到《变形金刚：塞伯坦的陨落》。\\n\\n请花片刻调整设置以获得最佳体验。\\n\\n您随时可在“设置”菜单中更改这些选项。",
    ("UIText.int", "MainMenu", "SaveContentWarning1"): "《变形金刚：塞伯坦的陨落》会定期将进度保存至硬盘。",
    ("UIText.int", "MainMenu", "SaveContentWarning2"): "上方图标显示期间，请勿关闭设备。",
    ("UIText.int", "Settings", "Settings"): "设置",
    ("UIText.int", "Settings", "Title"): "设置",
    ("UIText.int", "MainMenu", "Solo"): "单人战役",
    ("UIText.int", "MainMenu", "SoloDesc"): "体验塞伯坦的陨落之战。",
    ("Subtitles.int", "Subtitles", "Chapter1Outro00"): "变形金刚：塞伯坦的陨落",
    ("Subtitles.int", "Subtitles", "Chapter1Outro01"): "塞伯坦，我们汽车人誓死守护、抵御霸天虎的家园，已无法继续维系生命。",
    ("Subtitles.int", "Subtitles", "Chapter1Outro02"): "亿万年的内战带来了最惨痛的代价：星球的核心已经熄灭。",
    ("Subtitles.int", "Subtitles", "Chapter1Outro03"): "我们绝大多数人已抛弃家园，期盼在群星之间寻找新的生机。",
    ("Subtitles.int", "Subtitles", "Chapter1Outro04"): "我是擎天柱，汽车人的领袖。我们不知道还有多少同胞逃离了塞伯坦……",
}

src = json.load(open(SRC_JSON, "r", encoding="utf-8"))
entries = []
for fobj in src["files"]:
    short = fobj["short"]
    for rec in fobj["records"]:
        if rec["kind"] != "kv":
            continue
        k = (short, rec["section"], rec["key"])
        if k in POC_MAP:
            entries.append({"fi": fobj["fi"], "i": rec["i"], "en": rec["val"], "zh": POC_MAP[k]})

print(f"Matched {len(entries)} POC entries")
with open(POC_SHARD, "w", encoding="utf-8") as f:
    json.dump({"entries": entries}, f, ensure_ascii=False, indent=2)

build(POC_OUT, [POC_SHARD])
