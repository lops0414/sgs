#!/usr/bin/env python3
"""Fetch the LingTianYi Sanguosha rules site (GitBook) into local Markdown.

The site is a static GitBook under https://gltjk.com/sanguosha/rules/.
This script starts from info/index.html, recursively follows every same-site
link inside /sanguosha/rules/, extracts the main <section class="normal">
body into readable Markdown and writes one .md per page to
docs/lingtianyi_rules/.  The output directory is intentionally git-ignored:
it is an offline reference mirror, not source code.
"""
from __future__ import annotations

import argparse
import html
import posixpath
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from collections import deque
from html.parser import HTMLParser
from pathlib import Path

ORIGIN = "https://gltjk.com"
ROOT_PATH = "/sanguosha/rules/"
START_URL = ORIGIN + ROOT_PATH + "info/index.html"
ASSET_EXTS = {
    ".css", ".js", ".png", ".jpg", ".jpeg", ".gif", ".svg", ".ico", ".webp",
    ".woff", ".woff2", ".ttf", ".eot", ".map", ".json", ".zip", ".pdf",
    ".mp3", ".mp4", ".xml", ".appcache",
}


class MainContentParser(HTMLParser):
    """Extract and lightly markdown-ify the GitBook main content section."""

    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.in_target = False
        self.target_depth = 0
        self.skip_depth = 0
        self.out: list[str] = []
        self.title = ""
        self._in_title = False
        self._pre = False
        self._table_cell: list[str] | None = None
        self._table_row: list[str] | None = None

    def _emit(self, text: str) -> None:
        if text:
            self.out.append(text)

    def handle_starttag(self, tag: str, attrs) -> None:  # noqa: ANN001
        attrs_d = dict(attrs)
        classes = (attrs_d.get("class") or "").split()
        if tag == "title":
            self._in_title = True
            return
        if not self.in_target:
            if tag == "section" and "normal" in classes:
                self.in_target = True
                self.target_depth = 1
            return
        if tag == "section":
            self.target_depth += 1
        if tag in ("script", "style", "nav", "noscript"):
            self.skip_depth += 1
            return
        if self.skip_depth:
            return
        if tag in ("h1", "h2", "h3", "h4", "h5", "h6"):
            level = int(tag[1])
            self._emit("\n\n" + "#" * level + " ")
        elif tag == "p":
            self._emit("\n\n")
        elif tag == "br":
            self._emit("  \n")
        elif tag == "li":
            self._emit("\n- ")
        elif tag in ("ul", "ol"):
            self._emit("\n")
        elif tag == "blockquote":
            self._emit("\n\n> ")
        elif tag in ("strong", "b"):
            self._emit("**")
        elif tag in ("em", "i"):
            self._emit("*")
        elif tag == "code" and not self._pre:
            self._emit("`")
        elif tag == "pre":
            self._pre = True
            self._emit("\n\n```\n")
        elif tag == "hr":
            self._emit("\n\n---\n\n")
        elif tag == "tr":
            self._table_row = []
        elif tag in ("td", "th") and self._table_row is not None:
            self._table_cell = []
        elif tag == "img":
            alt = attrs_d.get("alt") or "图片"
            self._emit("[图片: " + alt + "]")
        elif tag == "a":
            pass

    def handle_endtag(self, tag: str) -> None:
        if tag == "title":
            self._in_title = False
            return
        if not self.in_target:
            return
        if tag in ("script", "style", "nav", "noscript"):
            if self.skip_depth:
                self.skip_depth -= 1
            return
        if self.skip_depth:
            return
        if tag == "section":
            self.target_depth -= 1
            if self.target_depth <= 0:
                self.in_target = False
            return
        if tag in ("h1", "h2", "h3", "h4", "h5", "h6", "p", "blockquote"):
            self._emit("\n\n")
        elif tag in ("strong", "b"):
            self._emit("**")
        elif tag in ("em", "i"):
            self._emit("*")
        elif tag == "code" and not self._pre:
            self._emit("`")
        elif tag == "pre":
            self._pre = False
            self._emit("\n```\n\n")
        elif tag in ("td", "th") and self._table_row is not None and self._table_cell is not None:
            cell = " ".join("".join(self._table_cell).split())
            self._table_row.append(cell)
            self._table_cell = None
        elif tag == "tr" and self._table_row is not None:
            if any(c.strip() for c in self._table_row):
                self._emit("\n| " + " | ".join(self._table_row) + " |")
            self._table_row = None
        elif tag in ("table", "ul", "ol"):
            self._emit("\n")

    def handle_data(self, data: str) -> None:
        if self._in_title:
            self.title += data
            return
        if not self.in_target or self.skip_depth:
            return
        if self._table_cell is not None:
            self._table_cell.append(data)
            return
        if self._pre:
            self._emit(data)
            return
        text = re.sub(r"[ \t\r\n]+", " ", data)
        if text:
            self._emit(text)

    def text(self) -> str:
        raw = "".join(self.out)
        raw = raw.replace("\u00a0", " ")
        raw = re.sub(r"[ \t]+\n", "\n", raw)
        raw = re.sub(r"\n{3,}", "\n\n", raw)
        lines = [line.rstrip() for line in raw.splitlines()]
        return "\n".join(lines).strip() + "\n"


class LinkParser(HTMLParser):
    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.hrefs: list[str] = []

    def handle_starttag(self, tag: str, attrs) -> None:  # noqa: ANN001
        if tag == "a":
            href = dict(attrs).get("href")
            if href:
                self.hrefs.append(href)


def fetch(url: str, retries: int = 3) -> str:
    last_err: Exception | None = None
    for attempt in range(retries):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "sgs-rules-archiver/1.0"})
            with urllib.request.urlopen(req, timeout=25) as resp:
                charset = resp.headers.get_content_charset() or "utf-8"
                return resp.read().decode(charset, errors="replace")
        except Exception as err:  # noqa: BLE001
            last_err = err
            time.sleep(0.4 * (attempt + 1))
    raise RuntimeError(f"failed to fetch {url}: {last_err}")


def normalize(url: str) -> str | None:
    parsed = urllib.parse.urlparse(url)
    if parsed.scheme not in ("http", "https"):
        return None
    if parsed.netloc.lower() not in ("gltjk.com", "www.gltjk.com"):
        return None
    # Some pages link with Windows-style backslashes (e.g. ..\\..\\glossary\\guo.html);
    # normalise them to POSIX separators and collapse ".." before validating.
    path = posixpath.normpath(parsed.path.replace("\\", "/"))
    if not path.startswith(ROOT_PATH):
        return None
    if path.endswith("/"):
        path += "index.html"
    suffix = Path(path).suffix.lower()
    if suffix and suffix not in (".html", ".htm"):
        return None
    if not suffix:
        if path.endswith("/index"):
            path += ".html"
        else:
            return None
    return ORIGIN + path


def local_name(path: str) -> str:
    rel = path[len(ROOT_PATH):].lstrip("/")
    if not rel:
        rel = "index.html"
    if rel.endswith("/"):
        rel += "index.html"
    if rel.endswith(".html") or rel.endswith(".htm"):
        rel = rel[: rel.rfind(".")] + ".md"
    else:
        rel = rel + ".md"
    parts = [p for p in rel.split("/") if p not in ("", ".", "..")]
    return "/".join(parts)


def main() -> int:
    here = Path(__file__).resolve().parent.parent
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(here / "docs" / "lingtianyi_rules"))
    ap.add_argument("--delay", type=float, default=0.05)
    args = ap.parse_args()
    out_dir = Path(args.out).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    seen: set[str] = set()
    pages: list[tuple[str, str, str]] = []
    queue: deque[tuple[str, str]] = deque([(START_URL, "info/index.html")])
    failures: list[tuple[str, str]] = []
    while queue:
        url, label = queue.popleft()
        if url in seen:
            continue
        seen.add(url)
        try:
            raw = fetch(url)
        except Exception as err:  # noqa: BLE001
            failures.append((url, str(err)))
            print(f"[WARN] {url}: {err}", file=sys.stderr)
            continue
        lp = LinkParser()
        lp.feed(raw)
        for href in lp.hrefs:
            if href.startswith("#") or href.startswith("javascript:"):
                continue
            absolute = urllib.parse.urljoin(url, href)
            norm = normalize(absolute)
            if norm and norm not in seen:
                parsed_path = urllib.parse.urlparse(norm).path
                if parsed_path.endswith("/"):
                    parsed_path += "index.html"
                queue.append((norm, parsed_path))
        parser = MainContentParser()
        parser.feed(raw)
        body = parser.text()
        if not body.strip() or body.strip() == "**" or len(body.strip()) < 2:
            # fall back: strip tags from the whole document body
            plain = re.sub(r"<(script|style)[^>]*>.*?</\1>", " ", raw, flags=re.S | re.I)
            plain = re.sub(r"<[^>]+>", "\n", plain)
            body = re.sub(r"\n{3,}", "\n\n", html.unescape(plain)).strip() + "\n"
        title = " ".join(parser.title.split()) or urllib.parse.urlparse(url).path
        md_rel = local_name(urllib.parse.urlparse(url).path)
        header = f"# {title}\n\n> 来源：{url}\n\n"
        target = out_dir / md_rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(header + body, encoding="utf-8")
        pages.append((md_rel, title, url))
        if args.delay:
            time.sleep(args.delay)

    pages.sort(key=lambda item: item[0])
    index_lines = [
        "# 凌天翼三国杀规则集离线镜像索引",
        "",
        f"来源入口：{START_URL}",
        f"已抓取页面：{len(pages)} 页（失败 {len(failures)} 页）",
        "",
        "| 本地文件 | 标题 | 原始 URL |",
        "| --- | --- | --- |",
    ]
    for md_rel, title, url in pages:
        index_lines.append(f"| [{md_rel}]({md_rel}) | {title} | {url} |")
    if failures:
        index_lines += ["", "## 抓取失败", ""] + [f"- {u}: {e}" for u, e in failures]
    (out_dir / "INDEX.md").write_text("\n".join(index_lines) + "\n", encoding="utf-8")
    print(f"fetched {len(pages)} pages, failures={len(failures)} -> {out_dir}")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
