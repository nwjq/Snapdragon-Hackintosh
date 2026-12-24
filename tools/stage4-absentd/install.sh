#!/bin/bash
# 在目标机上以 root 运行：install.sh <x1e-absentd 路径>
# 内核按启动参数 k27-deny-exec 拦下 mobileactivationd 和 ospredictiond，装好替身后改由替身顶上，立即生效。
# xprotectd 和 endpointsecurityd 需要 EndpointSecurity 驱动，prngseedd 需要安全隔区，本机都没有，会一直失败重启，这里停用。
# 恢复：launchctl enable system/<服务名> 后重启，并删除替身。
set -euo pipefail
[ "$(id -u)" = 0 ] && [ -f "${1:-}" ] || { echo "用法（root）: $0 <x1e-absentd>" >&2; exit 1; }
install -d -o root -g wheel -m 755 /usr/local/libexec
codesign -f -s - "$1"
install -o root -g wheel -m 755 "$1" /usr/local/libexec/x1e-absentd
for service in com.apple.security.xprotectd com.apple.endpointsecurity.endpointsecurityd com.apple.prngseedd; do
  launchctl disable "system/$service"
  launchctl bootout "system/$service" 2>/dev/null || true
done
