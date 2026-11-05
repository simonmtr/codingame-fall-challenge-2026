#!/bin/sh
cd "$(dirname "$0")/.."
ITERS=100 ROLLOUT=1 exec ./v4
