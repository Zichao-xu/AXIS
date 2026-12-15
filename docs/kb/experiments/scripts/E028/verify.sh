set -euo pipefail
cd platform/linux/kmod
sed '/^ready$/a\
for dst in 10.77.0.2 fd00:77::2; do\
 "${B[@]}" python3 "$CHECK" server "$dst" \& pid=$!\
 sleep .2\
 "${A[@]}" python3 "$CHECK" client "$dst"\
 wait "$pid"\
done' test/dual-stack.sh | bash
