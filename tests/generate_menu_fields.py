"""Collect named Config members touched directly by the player F1 menu."""
from pathlib import Path
import re
import sys

menu = Path(__file__).resolve().parents[1] / 'src' / 'dll'
source = (menu / 'menu.cpp').read_text(encoding='utf-8')
for name in re.findall(r'^#include "([^"]+\.inl)"', source, re.M):
    source += '\n' + (menu / name).read_text(encoding='utf-8')
source = re.sub(r'//[^\n]*|/\*.*?\*/', '', source, flags=re.S)
# Discard development-only blocks, preserving their player-side #else.
stack = []
fields = set()
for line in source.splitlines():
    directive = line.strip()
    if directive.startswith('#if'):
        stack.append(directive == '#if HALOMCCVR_DEV_DIAGNOSTICS')
    elif directive == '#else' and stack and stack[-1]:
        stack[-1] = False
    elif directive == '#endif':
        stack.pop()
    elif not any(stack):
        fields.update(re.findall(r'\bg_config\s*\.\s*(\w+)', line))
if stack or not fields:
    raise SystemExit('Unexpected F1 menu structure')
Path(sys.argv[1]).write_text(''.join(f'CHECK_SETTING({name})\n' for name in sorted(fields)), encoding='ascii')
print(f'Checking {len(fields)} directly referenced F1 config members')
