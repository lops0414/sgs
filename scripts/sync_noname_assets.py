#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""同步无名杀（noname）标准包 + 军争篇美术资源到 web/assets/。

用法：
    python scripts/sync_noname_assets.py [--src D:/todo/noname.full] [--out web/assets]

仅复制：
  * 标准版 25 名武将立绘 -> web/assets/generals/<engine general id>.jpg
  * 标准版 + 军争篇卡牌图 -> web/assets/cards/<noname card key>.png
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
}

# 无名杀 image/card 下的卡牌键名（标准版 + 军争篇）。
# 火杀 / 雷杀在无名杀中复用 sha.png（前端用色彩叠层区分）。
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

    print(f"[sync] generals target={len(GENERALS)}  cards target={len(CARD_KEYS)}  bg target={len(BACKGROUNDS)} (new bg={bg_copied})")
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
