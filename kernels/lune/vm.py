#!/usr/bin/env python3
"""Tmr-Hiro ADV System script VM emulator (v0.1, research).

Usage: python3 vm.py [entry] [--auto] [--max=N] [--trace]
"""
import sys
import struct
import re
from srp import GAME_DIR, load_pac, sw


def raw_text(b):
    try:
        return sw(b).decode('cp932')
    except Exception:
        return sw(b).decode('cp932', 'replace')


class ScriptVM:
    def __init__(self, pac_path=GAME_DIR + "srp.pac", auto=False,
                 max_steps=200000, trace=False):
        self.data, self.ents, self.order = load_pac(pac_path)
        self.auto = auto
        self.max_steps = max_steps
        self.trace = trace
        self.cur = None
        self.prog = []
        self.ip = 0
        self.stack = []
        self.labels = {}
        self.vars = {}
        self.steps = 0

    # ---------- loading / decoding ----------
    @staticmethod
    def decode(raw):
        out = []
        p = 4
        while p + 2 <= len(raw):
            ln = struct.unpack_from('<H', raw, p)[0]
            if ln < 4 or p + 2 + ln > len(raw):
                break
            body = raw[p + 2:p + 2 + ln]
            g, op = struct.unpack_from('<HH', body, 0)
            out.append((p, ln, g, op, body[4:]))
            p += 2 + ln
        return out

    def load(self, name):
        if name not in self.ents:
            print(f"[warn] script not found: {name}")
            return False
        o, s = self.ents[name]
        prog = self.decode(self.data[o:o + s])
        labels = {}
        for i, item in enumerate(prog):
            g, op, payload = item[2], item[3], item[4]
            if g == 0x10 and op == 0:
                labels[raw_text(payload)] = i
        self.cur = name
        self.prog = prog
        self.labels = labels
        self.ip = 0
        return True

    def restore(self, name, ip):
        self.load(name)
        self.ip = ip

    # ---------- main loop ----------
    def step(self):
        if self.ip >= len(self.prog):
            self.do_return()
            return
        pos, ln, g, op, payload = self.prog[self.ip]
        self.ip += 1
        self.steps += 1
        data = sw(payload)
        if self.trace:
            print(f"  @{self.cur}[{self.ip - 1}] G={g:02x} OP={op:04x} {data[:28]!r}")
        if g == 0x00:
            self.op_text(op, data)
        elif g == 0x10:
            self.op_scenario(op, data)
        elif g == 0x50:
            self.op_sys50(op, data)
        elif g == 0x20:
            self.op_g20(op, data)
        elif g == 0x30:
            self.op_g30(op, data)
        elif g == 0x40:
            self.op_g40(op, data)
        else:
            print(f"[unhandled group {g:#x} op {op:#x}]")

    # ---------- group 0x00 : text ----------
    def op_text(self, op, data):
        t = data.decode('cp932', 'replace')
        if op == 0x50:            # window / wait params, not text
            if self.trace:
                print(f"  [text op 0x50] {t!r}")
            return
        if op == 0:
            self.say('', t)
            return
        parts = t.split(',')
        voice = ''
        if len(parts) >= 3 and re.match(r'^C[0-9a-fA-F]{4,}$', parts[-1].strip()):
            voice = parts[-1].strip()
            parts = parts[:-1]
        if len(parts) >= 2:
            self.say(parts[0], ','.join(parts[1:]).rstrip(','), voice)
        else:
            self.say('', t)

    # ---------- group 0x10 : scenario control ----------
    def op_scenario(self, op, data):
        if op == 0:        # label
            return
        if op == 1:        # goto
            self.goto_target(data, push=False)
        elif op == 2:      # call
            self.goto_target(data, push=True)
        elif op == 3:      # return
            self.do_return()
        elif op == 4:      # conditional goto label
            self.goto_target(data, push=False, cond=True)
        elif op == 0x14:   # choice
            self.do_choice(data)
        else:
            if self.trace:
                print(f"  [scenario op {op:#x}] {data[:40]!r}")

    def goto_target(self, data, push=False, cond=False):
        if len(data) < 3:
            return
        kind = data[1]
        rest = data[2:]
        if cond:
            m = re.search(rb'([A-Za-z0-9_]+)$', rest)
            if m:
                rest = m.group(1)
                kind = 1
        if kind == 2:
            target = rest.decode('cp932', 'replace').split(',')[0]
            if push:
                self.stack.append((self.cur, self.ip))
            self.load(target)
        else:
            label = rest.decode('cp932', 'replace')
            if label in self.labels:
                if push:
                    self.stack.append((self.cur, self.ip))
                self.ip = self.labels[label]
            elif self.trace:
                print(f"  [label not found {label!r} in {self.cur}]")

    def do_return(self):
        if self.stack:
            name, ip = self.stack.pop()
            self.restore(name, ip)
        else:
            self.ip = len(self.prog)

    def do_choice(self, data):
        body = data[3:] if len(data) > 3 else data
        parts = [x for x in body.split(b' d') if x]
        opts = []
        for p in parts:
            s = p.decode('cp932', 'replace').strip().strip(',')
            if ',' in s:
                text, label = s.rsplit(',', 1)
            else:
                text, label = s, ''
            opts.append((text.strip(), label.strip()))
        print("\n  [choice]")
        for i, (t, lab) in enumerate(opts):
            print(f"   [{i}] {t}  -> {lab}")
        if self.auto or not opts:
            pick = 0
        else:
            pick = None
            while pick is None:
                a = input("  pick> ").strip()
                if a.isdigit() and int(a) < len(opts):
                    pick = int(a)
        t, lab = opts[pick]
        print(f"   => {t}")
        if lab in self.labels:
            self.ip = self.labels[lab]

    def say(self, name, text):
        text = text.replace('\uff04\u03b1', '').replace('\uff04\u03b2', '')
        if name:
            print(f"\n{name}\n  {text}")
        else:
            print(f"\n{text}")

    # ---------- other groups (v0: logging only) ----------
    def op_sys50(self, op, data):
        if self.trace:
            print(f"   [G50 op {op:#x}] {data[:16].hex()}")

    def op_g20(self, op, data):
        if self.trace:
            print(f"   [G20 op {op:#x}] {data.decode('cp932', 'replace')!r}")

    def op_g30(self, op, data):
        if self.trace:
            print(f"   [G30 op {op:#x}] len={len(data)}")

    def op_g40(self, op, data):
        if self.trace:
            print(f"   [G40 op {op:#x}] {data[:16].hex()}")

    def run(self, entry="90_00_n0"):
        self.load(entry)
        while self.steps < self.max_steps and (self.ip < len(self.prog) or self.stack):
            self.step()


if __name__ == "__main__":
    entry = next((a for a in sys.argv[1:] if not a.startswith('--')), "90_00_n0")
    mx = next((a.split('=')[1] for a in sys.argv if a.startswith('--max=')), "200000")
    vm = ScriptVM(auto='--auto' in sys.argv, trace='--trace' in sys.argv,
                  max_steps=int(mx))
    vm.run(entry)
    print(f"\n[emu] ended: script={vm.cur} ip={vm.ip}/{len(vm.prog)} steps={vm.steps}")
