# -*- coding: utf-8 -*-
"""GP1247AI VFD 兜底一行命令推送 CLI（零第三方依赖）。

用法:
  python vfd_notify.py "标题" "正文" [--source Antigravity] [--priority 0|1]
                       [--melody 0|1|2|3] [--ip 192.168.x.x] [--config config.json]
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description="GP1247AI VFD 一行命令兜底推送")
    ap.add_argument("title", help="通知标题（<=47 UTF-8 字节，自动截断）")
    ap.add_argument("body", nargs="?", default="", help="通知正文（<=95 UTF-8 字节，自动截断）")
    ap.add_argument("--source", default="Companion", help="来源（<=15 UTF-8 字节）")
    ap.add_argument("--priority", type=int, default=0, choices=[0, 1], help="0=普通 1=高优弹窗")
    ap.add_argument("--melody", type=int, default=0, choices=[0, 1, 2, 3], help="0=默认 1=AI完工 2=提示 3=告警")
    ap.add_argument("--ip", default=None, help="VFD IP/域名；不传则读取 config.json 的 vfd_ip")
    ap.add_argument("--config", default=None, help="config.json 路径（默认同目录 config.json）")
    ap.add_argument("--dry-run", action="store_true", help="仅打印将发送的字段，不发请求")
    args = ap.parse_args(argv)

    timeout = 3.0
    if args.ip:
        target = args.ip
    else:
        cfg = common.ensure_config(args.config, lambda m: common.log("cli", m))
        target = cfg.get("vfd_ip", common.DEFAULT_CONFIG["vfd_ip"])
        try:
            timeout = float(cfg.get("timeout_sec", 3.0) or 3.0)
        except Exception:
            timeout = 3.0

    fields = common.effective_notify_fields(args.source, args.title, args.body, args.priority, args.melody)
    if not fields["title"] and not fields["body"]:
        common.safe_print("错误: 标题与正文均为空")
        return 2
    if args.dry_run:
        common.safe_print("[dry-run] POST http://{}/api/notify {}".format(
            str(target).replace("http://", "").replace("https://", "").rstrip("/"),
            json.dumps(fields, ensure_ascii=False)))
        return 0
    try:
        status, resp = common.post_form(target, "/api/notify", fields, timeout=timeout)
    except Exception as e:
        common.safe_print("推送失败（设备离线或地址不可达）: {}".format(e))
        return 1
    ok = 200 <= int(status) < 300
    common.safe_print("推送{} -> HTTP {} | {} | {}".format(
        "成功" if ok else "失败", status, fields["source"], fields["title"]))
    if resp:
        common.safe_print("设备响应: {}".format(resp.strip()[:200]))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
