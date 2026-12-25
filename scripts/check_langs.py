#!/usr/bin/env python3
"""Validate external lang/*.lang files against src/strings.h."""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)


def parse_list():
    src = open('src/strings.h', encoding='utf-8').read()
    m = re.search(r'#define PT_STRING_LIST\(X\) (.*?)\n\n#define PT_DURATION_MIN', src, re.S)
    assert m, 'cannot find PT_STRING_LIST'
    entries = []
    for line in m.group(1).splitlines():
        mm = re.match(r'\s*X\((\w+),\s*(.*?)\)\s*\\?\s*$', line)
        if not mm:
            continue
        key, expr = mm.group(1), mm.group(2).strip().rstrip('\\').strip()
        inq, i = False, 0
        while i < len(expr):
            c = expr[i]
            if c == '"' and (i == 0 or expr[i - 1] != '\\'):
                inq = not inq
            if c == ',' and not inq:
                break
            i += 1
        en = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', expr[i + 1:]))
        entries.append((key, en.replace('\\n', '\n')))
    return entries


def placeholders(s):
    return re.findall(r'%[sd]', s)


def main():
    entries = parse_list()
    ref = dict(entries)
    max_files = int(re.search(r'#define PT_EXT_LANG_MAX_FILES\s+(\d+)',
                              open('src/ui.h', encoding='utf-8').read()).group(1))
    files = sorted(glob.glob('lang/*.lang'))
    errors = []
    if len(files) > max_files:
        errors.append(f'too many language files: {len(files)} > {max_files}')
    for path in files:
        raw = open(path, 'rb').read()
        if len(raw) > 65536:
            errors.append(f'{path}: file exceeds 64 KiB')
            continue
        try:
            text = raw.decode('utf-8')
        except UnicodeDecodeError as e:
            errors.append(f'{path}: invalid UTF-8 ({e})')
            continue
        seen = {}
        for lineno, line in enumerate(text.splitlines(), 1):
            if not line or line.startswith('#'):
                continue
            if '=' not in line:
                errors.append(f'{path}:{lineno}: missing "="')
                continue
            key, val = line.split('=', 1)
            if key in seen:
                errors.append(f'{path}:{lineno}: duplicate key {key}')
                continue
            seen[key] = val
            if not val:
                errors.append(f'{path}:{lineno}: empty value for {key}')
                continue
            if key == 'LANG_NAME':
                continue
            if key not in ref:
                errors.append(f'{path}:{lineno}: unknown key {key}')
                continue
            if placeholders(val) != placeholders(ref[key]):
                errors.append(f'{path}:{lineno}: placeholder mismatch for {key}: '
                              f'{placeholders(val)} vs {placeholders(ref[key])}')
            if re.search(r'%(?![sd%])', val):
                errors.append(f'{path}:{lineno}: invalid % specifier in {key}')
        if 'LANG_NAME' not in seen:
            errors.append(f'{path}: missing LANG_NAME')
    if errors:
        print('\n'.join(errors), file=sys.stderr)
        return 1
    print(f'OK: {len(files)} language files validated against {len(entries)} keys')
    return 0


if __name__ == '__main__':
    sys.exit(main())
