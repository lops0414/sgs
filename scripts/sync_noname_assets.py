#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""同步无名杀（noname）标准包 + 军争篇美术资源到 web/assets/。

用法：
    python scripts/sync_noname_assets.py [--src D:/todo/noname.full] [--out web/assets]

仅复制：
  * 标准版 25 名 + 风火林山 32 名扩展武将立绘 -> web/assets/generals/<engine general id>.jpg
  * 标准版 + 军争篇卡牌图 -> web/assets/cards/<noname card key>.png
  * 火杀 / 雷杀官方基础原图（本地无名杀 sha.png 原样复制为 sha_fire.png / sha_thunder.png；官方以牌名色/描边区分属性）
  * 古风牌桌背景 -> web/assets/bg/table_bg.jpg（含备选 table_bg_alt.jpg）

文件命名与引擎的 general.id / 牌名映射（web/asset_map.js）一一对应，
避免中文文件名在 URL 编码下加载失败。web/assets/ 已加入 .gitignore，
任何人克隆仓库后执行本脚本即可一键复现全部美术资源。
"""

from __future__ import annotations

import argparse
import shutil
import sys
from pathlib import Path

# 引擎 general.id -> 无名杀 image/character 下的文件名（不含后缀）
GENERALS = {
    "caocao": "caocao",
    "simayi": "simayi",
    "xiahoudun": "xiahoudun",
    "zhangliao": "zhangliao",
    "xuchu": "xuzhu",  # 无名杀中许褚的立绘文件名为 xuzhu.jpg
    "guojia": "guojia",
    "zhenji": "zhenji",
    "liubei": "liubei",
    "guanyu": "guanyu",
    "zhangfei": "zhangfei",
    "zhugeliang": "zhugeliang",
    "zhaoyun": "zhaoyun",
    "machao": "machao",
    "huangyueying": "huangyueying",
    "sunquan": "sunquan",
    "ganning": "ganning",
    "lvmeng": "lvmeng",
    "huanggai": "huanggai",
    "zhouyu": "zhouyu",
    "daqiao": "daqiao",
    "luxun": "luxun",
    "sunshangxiang": "sunshangxiang",
    "huatuo": "huatuo",
    "lvbu": "lvbu",
    "diaochan": "diaochan",
    # ---- 风火林山扩展武将（local noname 立绘文件名与 engine id 的映射） ----
    "xiahouyuan": "re_xiahouyuan",
    "caoren": "old_caoren",
    "huangzhong": "re_huangzhong",
    "weiyan": "re_weiyan",
    "xiaoqiao": "xiaoqiao",
    "zhoutai": "old_zhoutai",
    "zhangjiao": "sp_zhangjiao",
    "yuji": "re_yuji",
    "dianwei": "dianwei",
    "xunyu": "xunyu",
    "wolong": "sp_zhugeliang",
    "pangtong": "pangtong",
    "taishici": "taishici",
    "pangde": "re_pangde",
    "yuanshao": "re_yuanshao",
    "yanliangwenchou": "yanwen",
    "xuhuang": "re_xuhuang",
    "caopi": "caopi",
    "menghuo": "menghuo",
    "zhurong": "zhurong",
    "sunjian": "sunjian",
    "lusu": "re_lusu",
    "dongzhuo": "dongzhuo",
    "jiaxu": "jiaxu",
    "zhanghe": "zhanghe",
    "dengai": "dengai",
    "jiangwei": "jiangwei",
    "liushan": "liushan",
    "sunce": "sunce",
    "zhangzhaozhanghong": "zhangzhang",
    "zuoci": "zuoci",
    "caiwenji": "caiwenji",
}

# 无名杀 image/card 下的卡牌键名（标准版 + 军争篇）。
# 属性杀使用本地无名杀官方 sha.png 底图（见下方 ELEMENTAL_CARD_ART），不拿其他牌图顶包。
CARD_KEYS = [
    # 基本牌
    "sha", "shan", "tao", "jiu",
    # 锦囊牌
    "juedou", "wuzhong", "guohe", "shunshou", "nanman", "wanjian",
    "taoyuan", "wugu", "jiedao", "wuxie", "lebu", "shandian",
    "huogong", "tiesuo", "bingliang",
    # 装备牌：武器
    "zhuge", "cixiong", "qinggang", "qinglong", "zhangba", "guanshi",
    "fangtian", "qilin", "hanbing", "guding", "zhuque",
    # 装备牌：防具
    "bagua", "renwang", "tengjia", "baiyin",
    # 装备牌：+1 马
    "chitu", "dawan", "zixin", "hualiu",
    # 装备牌：-1 马
    "dilu", "jueying", "zhuahuang",
]

# 本地无名杀 image/card 下没有独立的 sha_fire/sha_thunder 文件；
# noname 源码（library/element/card.js、ui/create/index.js）在 sha 带 fire/thunder nature 时
# 默认仍加载 image/card/sha.png，并通过 .card.fullskin.fire/.thunder 的牌名色与描边区分。
# 这里将官方 sha.png 原字节复制为语义化文件名，前端按 nature 加载并复刻官方牌名色/微标，
# 不拿其他牌图顶包、不做染色滤镜、不重绘。
ELEMENTAL_CARD_ART = {
    "sha_fire": "sha",
    "sha_thunder": "sha",
}

# 无名杀 image/background 下的古风暗调桌面背景：
#   table_bg.jpg     —— 主牌桌纹理（ol_bg：青铜古纹，经暗角压边后不抢眼）
#   table_bg_alt.jpg —— 备选纹理（shengshi：水墨古城，可用于主题切换）
BACKGROUNDS = {
    "table_bg.jpg": "ol_bg.jpg",
    "table_bg_alt.jpg": "shengshi_bg.jpg",
}

IMAGE_EXTS = (".jpg", ".jpeg", ".png", ".webp")


def find_source(base: Path, stem: str) -> Path | None:
    for ext in IMAGE_EXTS:
        p = base / f"{stem}{ext}"
        if p.is_file():
            return p
    return None


def copy_if_needed(src: Path, dst: Path) -> bool:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.is_file() and dst.stat().st_size == src.stat().st_size:
        return False
    shutil.copy2(src, dst)
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="同步无名杀标准+军争美术资源")
    ap.add_argument("--src", default="D:/todo/noname.full", help="无名杀根目录")
    ap.add_argument("--out", default=str(Path(__file__).resolve().parent.parent / "web" / "assets"), help="输出目录（web/assets）")
    args = ap.parse_args()

    src_root = Path(args.src)
    out_root = Path(args.out)
    src_char = src_root / "image" / "character"
    src_card = src_root / "image" / "card"
    if not src_char.is_dir() or not src_card.is_dir():
        print(f"[error] 未找到无名杀资源目录：{src_char} / {src_card}", file=sys.stderr)
        return 1

    missing: list[str] = []
    copied = 0
    kept = 0

    # 武将立绘：统一为 <id>.jpg
    for gid, src_stem in GENERALS.items():
        src = find_source(src_char, src_stem)
        if not src:
            missing.append(f"character/{src_stem}.*  (for {gid})")
            continue
        dst = out_root / "generals" / f"{gid}.jpg"
        if copy_if_needed(src, dst):
            copied += 1
        else:
            kept += 1

    # 卡牌图：保持无名杀原始键名 + 原后缀
    for key in CARD_KEYS:
        src = find_source(src_card, key)
        if not src:
            missing.append(f"card/{key}.*")
            continue
        dst = out_root / "cards" / f"{key}{src.suffix.lower()}"
        if copy_if_needed(src, dst):
            copied += 1
        else:
            kept += 1

    # 属性杀独立原图：本地无名杀源文件按原字节复制为语义化文件名
    for out_key, src_stem in ELEMENTAL_CARD_ART.items():
        src = find_source(src_card, src_stem)
        if not src:
            missing.append(f"card/{src_stem}.*  (for {out_key})")
            continue
        dst = out_root / "cards" / f"{out_key}{src.suffix.lower()}"
        if copy_if_needed(src, dst):
            copied += 1
        else:
            kept += 1

    # 牌桌背景：复制到 web/assets/bg/，前端缺失时自动降级为深青墨径向渐变
    src_bg = src_root / "image" / "background"
    bg_copied = 0
    for dst_name, src_name in BACKGROUNDS.items():
        src = find_source(src_bg, Path(src_name).stem)
        if not src:
            missing.append(f"background/{src_name}")
            continue
        dst = out_root / "bg" / dst_name
        if copy_if_needed(src, dst):
            copied += 1
            bg_copied += 1
        else:
            kept += 1

    print(f"[sync] generals target={len(GENERALS)}  cards target={len(CARD_KEYS)}  elemental target={len(ELEMENTAL_CARD_ART)}  bg target={len(BACKGROUNDS)} (new bg={bg_copied})")
    print(f"[sync] copied={copied} unchanged={kept} missing={len(missing)}")
    print(f"[sync] output: {out_root}")
    if missing:
        print("[sync] MISSING:", file=sys.stderr)
        for m in missing:
            print("  -", m, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
