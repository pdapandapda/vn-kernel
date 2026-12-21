#!/usr/bin/env python3
"""Unpack all script/macro entries of srp.pac into readable files.

Usage: python3 unpack_srp.py [srp.pac] [out_dir]
Outputs:
  <out>/raw/<name>.bin        exact entry bytes
  <out>/scripts/<name>.txt    annotated instruction listing (token format)
  <out>/macros/<name>.txt     decoded text-token entries (_system/_var/...)
  <out>/index.tsv             entry table
  <out>.zip                   archive of the output directory
"""
import os
import re
import struct
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from srp import GAME_DIR, load_pac, sw  # noqa: E402

VOICE_RE = re.compile(r"^C[0-9a-fA-F]{6,}$")


def dec(raw):
    try:
        return raw.decode("cp932")
    except Exception:
        return raw.decode("cp932", "replace")


def printable(s):
    return bool(s) and all(ch.isprintable() or ch in "\r\n\t" for ch in s)


def esc(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t") + '"'


def parse_script(b):
    declared = struct.unpack_from("<I", b, 0)[0] if len(b) >= 4 else 0
    p = 4
    out = []
    while p + 2 <= len(b):
        ln = struct.unpack_from("<H", b, p)[0]
        if ln < 4 or p + 2 + ln > len(b):
            break
        body = b[p + 2:p + 2 + ln]
        g, op = struct.unpack_from("<HH", body, 0)
        out.append((p, ln, g, op, body[4:]))
        p += 2 + ln
    return declared, out, p


def parse_text_tokens(b):
    p = 0
    out = []
    while p + 2 <= len(b):
        ln = struct.unpack_from("<H", b, p)[0]
        if ln == 0 or p + 2 + ln > len(b):
            break
        out.append(b[p + 2:p + 2 + ln])
        p += 2 + ln
    return out, p


def split_say(s, has_speaker=True):
    """Return (speaker, text, voice, extra)."""
    parts = s.split(",")
    voice = ""
    if parts and VOICE_RE.match(parts[-1].strip()):
        voice = parts[-1].strip()
        parts = parts[:-1]
    if has_speaker:
        if not parts:
            return "", "", voice, ""
        spk = parts[0]
        txt = ",".join(parts[1:]) if len(parts) > 1 else parts[0]
        return spk, txt, voice, ""
    return "", ",".join(parts), voice, ""


def fmt_generic(g, op, data):
    raw = sw(data)
    s = dec(raw)
    if printable(s) and any(ch.isprintable() and ch not in " \t" for ch in s):
        # mixed binary prefix + text: show hex prefix then quoted text
        # find first printable run
        m = re.search(r"[\x20-\x7e\u3000-\u9fff\uff00-\uffef]{2,}", s)
        if m and m.start() > 0:
            prefix = raw[:len(s[:m.start()].encode("cp932", "ignore"))]
            return "hex=%s text=%s" % (prefix.hex(" "), esc(m.group(0)[:120]))
        return esc(s[:160])
    return "hex=" + raw[:48].hex(" ")


def describe_script(name, data, labels, all_names):
    out = []
    for idx, (pos, ln, g, op, payload) in enumerate(data):
        raw = sw(payload)
        s = dec(raw)
        loc = "[%03d] @%04x " % (idx, pos)

        def lab(target):
            t = target.strip()
            if t in labels:
                return "%s -> #%d" % (t, labels[t])
            if t in all_names:
                return "%s (script)" % t
            return t

        if g == 0x00:
            if op == 0x00:
                body = 'NARR ' + esc(s)
            elif op == 0x01:
                _, txt, vid, _ = split_say(s, False)
                body = 'NARR_V ' + esc(txt) + (" voice=%s" % vid if vid else "")
            elif op in (0x02, 0x03, 0x04, 0x05, 0x06):
                spk, txt, vid, _ = split_say(s, True)
                body = 'SAY(%02x) speaker=%s text=%s' % (op, esc(spk), esc(txt))
                if vid:
                    body += " voice=" + vid
            elif op == 0x50:
                body = "TEXT_OP50 hex=" + raw.hex(" ")
            elif op == 0x51:
                body = "TEXT_OP51"
            elif op == 0x14:
                body = "MSG_FLAG hex=" + raw.hex(" ")
            else:
                body = fmt_generic(g, op, payload)
        elif g == 0x10:
            if op == 0x00:
                body = "LABEL " + s
            elif op in (0x01, 0x02):
                kind = raw[1] if len(raw) > 1 else 0
                rest = raw[2:].decode("cp932", "replace") if len(raw) > 2 else ""
                mn = "GOTO" if op == 0x01 else "CALL"
                tag = "script" if kind == 2 else "label"
                if kind == 2:
                    tgt = rest.split(",")[0]
                    body = "%s %s (rb=%02x)" % (mn, tgt, raw[0] if raw else 0)
                else:
                    body = "%s %s (rb=%02x)" % (mn, lab(rest), raw[0] if raw else 0)
            elif op == 0x03:
                body = "RET"
            elif op == 0x04:
                m = re.search(rb"[A-Za-z0-9_]{2,}$", raw)
                if m:
                    tgt = raw[m.start():].decode("ascii", "replace")
                    prefix = raw[:m.start()]
                    body = "IF_GOTO %s  cond=%s" % (lab(tgt), prefix.hex(" "))
                else:
                    body = "IF_GOTO hex=" + raw.hex(" ")
            elif op == 0x14:
                hdr = raw[:3]
                rest_s = dec(raw[3:])
                opts = []
                for chunk in re.split(r"(?:^|\s)d", rest_s):
                    chunk = chunk.strip().strip(",")
                    if not chunk:
                        continue
                    if "," in chunk:
                        t, l = chunk.rsplit(",", 1)
                        opts.append((t.strip(), l.strip()))
                    else:
                        opts.append((chunk, ""))
                body = "CHOICE n=%d" % len(opts)
                out.append(loc + "G10/0014 " + body + "  hdr=" + hdr.hex(" "))
                for i, (t, l) in enumerate(opts):
                    out.append("        [%d] %s -> %s" % (i, esc(t), lab(l) if l else "-"))
                continue
            elif op == 0x28:
                body = "MENU_WAIT"
            elif op == 0x29:
                body = "MENU_ON " + fmt_generic(g, op, payload)
            elif op == 0x2b:
                body = "MENU_DEF " + fmt_generic(g, op, payload)
            elif op == 0x32:
                if len(raw) >= 8:
                    x, y, w, h = struct.unpack_from("<4H", raw, 0)
                    label = dec(raw[8:]).split(",")[0]
                    body = "TITLE_ITEM x=%d y=%d w=%d h=%d label=%s" % (x, y, w, h, esc(label))
                else:
                    body = "TITLE_ITEM hex=" + raw.hex(" ")
            else:
                body = fmt_generic(g, op, payload)
        elif g == 0x20:
            if op == 0x0000:
                if len(raw) >= 2:
                    mode = raw[0] | (raw[1] << 8)
                    body = "BG %s mode=0x%04x" % (esc(dec(raw[2:])), mode)
                else:
                    body = "BG hex=" + raw.hex(" ")
            elif op == 0x0002:
                hdr = raw[:2].hex(" ")
                body = "GFX %s hdr=%s" % (esc(dec(raw[2:])), hdr)
            elif op == 0x0001:
                body = "GFX01 %s" % fmt_generic(g, op, payload)
            elif op == 0x00cb:
                hdr = raw[:3].hex(" ")
                txt = dec(raw[3:]).lstrip(",")
                body = "CHARA %s hdr=%s" % (esc(txt), hdr)
            elif op == 0x01fe:
                body = "EFX tag=0x%02x name=%s" % (raw[0] if raw else 0, esc(dec(raw[1:])))
            elif op in (0x01ff, 0x0200):
                body = "GLOW(%04x) %s" % (op, fmt_generic(g, op, payload))
            elif op == 0x01f4:
                body = "TIME %s" % fmt_generic(g, op, payload)
            else:
                body = fmt_generic(g, op, payload)
        elif g == 0x30:
            if op == 0x0000:
                body = "PLAY_BGM %s" % esc(dec(raw[4:]) if len(raw) > 4 else "")
            elif op == 0x0001:
                body = "STOP_BGM"
            elif op == 0x0002:
                v = raw[0] | (raw[1] << 8) if len(raw) >= 2 else 0
                body = "BGM_VOL %d" % v
            elif op == 0x0064:
                body = "PLAY_BRAND %s" % esc(dec(raw))
            elif op in (0x00c8, 0x012c, 0x012d, 0x0130, 0x0191):
                nm = dec(raw[4:]) if len(raw) > 4 else ""
                body = "PLAY_SE %s  (op=%04x)" % (esc(nm), op)
            elif op in (0x00ca, 0x012e):
                body = "STOP_SE (op=%04x)" % op
            elif op == 0x0192:
                body = "STOP_VOICE"
            elif op == 0x0384:
                body = "SND_INIT"
            else:
                body = fmt_generic(g, op, payload)
        elif g == 0x50:
            if op == 0x0015:
                body = "TITLE %s" % esc(s)
            elif op in (0x0028, 0x0029):
                ms = struct.unpack_from("<I", raw, 0)[0] if len(raw) >= 4 else 0
                body = "WAIT %dms (op=%04x)" % (ms, op)
            elif op == 0x0001:
                body = "WIN_CFG hex=" + raw.hex(" ")
            else:
                body = fmt_generic(g, op, payload)
        else:
            body = fmt_generic(g, op, payload)
        out.append(loc + ("G%02x/%04x " % (g, op)) + body)
    return out


def make_transcript(data):
    """Dialogue-only plain text for reading/translation."""
    lines = []
    for (pos, ln, g, op, payload) in data:
        raw = sw(payload)
        s = dec(raw)
        if g == 0x00:
            if op == 0x00:
                lines.append(s)
            elif op == 0x01:
                _, txt, vid, _ = split_say(s, False)
                lines.append(txt)
            elif op in (0x02, 0x03, 0x04, 0x05, 0x06):
                spk, txt, vid, _ = split_say(s, True)
                lines.append("%s：%s" % (spk, txt) if spk else txt)
        elif g == 0x10 and op == 0x14:
            lines.append("")
            for chunk in re.split(r"(?:^|\s)d", dec(raw[3:])):
                chunk = chunk.strip().strip(",")
                if not chunk:
                    continue
                if "," in chunk:
                    t, l = chunk.rsplit(",", 1)
                    lines.append("  ▶ %s  → %s" % (t.strip(), l.strip()))
                else:
                    lines.append("  ▶ %s" % chunk)
            lines.append("")
        elif g == 0x50 and op == 0x15:
            lines.append("【%s】" % s)
    return "\n".join(lines).strip() + "\n"


def main():
    pac = sys.argv[1] if len(sys.argv) > 1 else os.path.join(GAME_DIR, "srp.pac")
    outdir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "srp_unpacked")
    os.makedirs(os.path.join(outdir, "raw"), exist_ok=True)
    os.makedirs(os.path.join(outdir, "scripts"), exist_ok=True)
    os.makedirs(os.path.join(outdir, "macros"), exist_ok=True)
    os.makedirs(os.path.join(outdir, "transcripts"), exist_ok=True)

    data = open(pac, "rb").read()
    cnt, nl, off = struct.unpack("<HBI", data[:7])
    el = nl + 12
    entries = []
    for i in range(cnt):
        e = data[7 + i * el:7 + (i + 1) * el]
        nm = e[:nl].split(b"\0")[0].decode("ascii", "replace")
        rel, _z, size = struct.unpack("<III", e[nl:nl + 12])
        entries.append((nm, off + rel, size))

    all_names = {nm for nm, _, _ in entries}
    index_rows = []
    n_scripts = n_macros = 0
    total_ins = 0
    problems = []

    for nm, pos, size in entries:
        blob = data[pos:pos + size]
        with open(os.path.join(outdir, "raw", nm + ".bin"), "wb") as f:
            f.write(blob)
        if nm.startswith("_"):
            toks, end = parse_text_tokens(blob)
            lines = []
            for t in toks:
                s = dec(t)
                if printable(s):
                    lines.append(s)
                else:
                    lines.append("<<hex:%s>>" % t.hex(" "))
            with open(os.path.join(outdir, "macros", nm + ".txt"), "w", encoding="utf-8") as f:
                f.write("\n".join(lines) + "\n")
            if end != len(blob):
                problems.append("%s: text tokens ended at %d/%d" % (nm, end, len(blob)))
            index_rows.append((nm, "macro", pos, size, len(toks), os.path.join("macros", nm + ".txt")))
            n_macros += 1
            continue

        declared, toks, end = parse_script(blob)
        if declared != len(toks):
            problems.append("%s: declared tokens %d, parsed %d" % (nm, declared, len(toks)))
        if end != len(blob):
            problems.append("%s: token stream ended at %d/%d" % (nm, end, len(blob)))
        labels = {}
        for i, (p, ln, g, op, payload) in enumerate(toks):
            if g == 0x10 and op == 0x00:
                labels[dec(sw(payload))] = i
        lines = describe_script(nm, toks, labels, all_names)
        with open(os.path.join(outdir, "transcripts", nm + ".txt"), "w", encoding="utf-8") as f:
            f.write(make_transcript(toks))
        hdr = [
            "; script %s | offset 0x%x | size %d | tokens %d (declared %d)"
            % (nm, pos, size, len(toks), declared),
            "; payloads are bytewise nibble-swapped; text decoded as CP932",
            "; targets: #N = token index in this script",
            "",
        ]
        with open(os.path.join(outdir, "scripts", nm + ".txt"), "w", encoding="utf-8") as f:
            f.write("\n".join(hdr + lines) + "\n")
        index_rows.append((nm, "script", pos, size, len(toks), os.path.join("scripts", nm + ".txt")))
        n_scripts += 1
        total_ins += len(toks)

    with open(os.path.join(outdir, "index.tsv"), "w", encoding="utf-8") as f:
        f.write("name\ttype\toffset\tsize\ttokens\tfile\n")
        for r in index_rows:
            f.write("%s\t%s\t0x%x\t%d\t%d\t%s\n" % r)

    with open(os.path.join(outdir, "README.txt"), "w", encoding="utf-8") as f:
        f.write("srp.pac 完整解包\n")
        f.write("scripts/      355 个脚本条目的指令级可读列表（组/操作码、操作数、文本、跳转目标解析）\n")
        f.write("transcripts/  355 个脚本的纯对白/选项文本（便于阅读与翻译）\n")
        f.write("macros/       6 个文本宏条目（_system/_var/_filemacro/_charaview/_charafilemacro/_roulette_select）\n")
        f.write("raw/          361 个条目原始二进制\n")
        f.write("index.tsv     条目索引（名称/类型/偏移/大小/令牌数/文件）\n")

    zpath = outdir.rstrip("/") + ".zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for root, _dirs, files in os.walk(outdir):
            for fn in sorted(files):
                full = os.path.join(root, fn)
                z.write(full, os.path.relpath(full, outdir))

    print("entries=%d scripts=%d macros=%d instructions=%d" % (len(entries), n_scripts, n_macros, total_ins))
    print("output: %s" % outdir)
    print("archive: %s" % zpath)
    for p in problems:
        print("WARN", p)


if __name__ == "__main__":
    main()
