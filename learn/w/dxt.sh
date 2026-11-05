#!/bin/sh
cd "$(dirname "$0")/.."
ITERS=100 W_EXPOSE=10 W_UNIT=12 ITERS=0 exec ./v4
