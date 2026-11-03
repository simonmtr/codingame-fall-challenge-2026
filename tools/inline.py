#!/usr/bin/env python3
"""Inline local #include "..." files (recursively, once each) into one C++ file for CodinGame.
Usage: tools/inline.py bot4.cpp submit.cpp"""
import os, re, sys

seen = set()

def inline(path, defines):
    path = os.path.normpath(path)
    if path in seen:
        return ''
    seen.add(path)
    out = []
    for line in open(path):
        m = re.match(r'\s*#include "(.+)"', line)
        if m:
            out.append(inline(os.path.join(os.path.dirname(path), m.group(1)), defines))
        elif line.strip() == '#pragma once':
            continue
        else:
            out.append(line)
    return ''.join(out)

src, dst = sys.argv[1], sys.argv[2]
open(dst, 'w').write(inline(src, set()))
