#!/bin/bash
# SPDX-License-Identifier: MIT
# 仅供宏碁 27.3 Hexagon 启动项使用。Apple 服务只在本次开机中切换。
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
dir=/usr/local/libexec/acer-live-text
label=local.acer.live-text
job=/Library/LaunchDaemons/$label.plist
ane=com.x1e.aned
fail() { echo "$*" >&2; exit 1; }
[[ $EUID == 0 ]] || fail "请在宏碁上用 sudo 运行"
case ${1:-} in
  install)
    cd "$(dirname "$0")"
    [[ $(sysctl -n debug.x1e_cdsp_fw) == 1 && $(uname -r) == 27.3.0 ]] || fail "请从宏碁 27.3 Hexagon 项启动"
    [[ ! -e /Library/LaunchDaemons/$ane.plist ]] || fail "先执行 cdsp-npu/ane_system/rollback-aned.sh 恢复系统服务"
    for bin in /usr/local/bin/{x1e-npud,x1e-ane-stat} /usr/local/libexec/x1e-aned; do
      [[ -x $bin ]] || fail "缺少 $bin，请先安装 Hexagon 运行时"
    done
    install -d -o root -g wheel -m 755 "$dir"
    install -o root -g wheel -m 755 live-text.sh "$dir/"
    install -o root -g wheel -m 755 ../cdsp-npu/boot.sh "$dir/x1e-cdsp-npu-boot.sh"
    install -o root -g wheel -m 644 "../cdsp-npu/ane_system/$ane.plist" "$dir/"
    install -o root -g wheel -m 644 "$label.plist" "$job"
    echo "下次以 Hexagon 启动时生效"
    exit ;;
  remove)
    rm -f "$job"
    echo "下次启动后使用系统服务"
    exit ;;
  run) ;;
  *) fail "用法：live-text.sh install | remove | run" ;;
esac

[[ $(uname -r) == 27.3.0 ]] || exit 0
[[ $(sysctl -n debug.x1e_cdsp_fw 2>/dev/null) == 1 ]] || exit 0
[[ $(sysctl -n debug.x1e_ane_chipid) == 1 ]] || fail "缺少 ANE 兼容标识"
# 图形会话可能早于显示驱动的 VPU 接口。不能把查询失败当作已完成初始化。
video=
for ((i=0;i<90;i++)); do
  if pgrep -x WindowServer >/dev/null && video=$(sysctl -n debug.x1e_vpu_status 2>/dev/null); then
    break
  fi
  sleep 1
done
[[ -n $video ]] || fail "未进入图形会话或视频驱动未就绪"
# VPU 和 CDSP 共用 SMMU。先同步完成视频初始化，再由启动脚本复查状态。
case $video in
  'st=0 '*|'st=1 '*)
    sysctl -w debug.x1e_vpu_ctrl=1
    case "$(sysctl -n debug.x1e_vpu_status) " in
      'st=20 err=0 '*) ;;  # 其他客户端已完成初始化
      'st=1 err=0 '*mdt=0*' pas9=0/0x1 '*) sysctl -w debug.x1e_vpu_ctrl=2 ;;
      *) fail "VPU 固件预检失败" ;;
    esac ;;
esac
X1E_ACER_BUILD=$(sw_vers -buildVersion) "$dir/x1e-cdsp-npu-boot.sh"

# 开机磁盘繁忙时，先读入模块，避免在 DSP 等待下一次文件回调时才读盘。
skel=/usr/local/lib/dsp/libx1e_npu_skel.so
if [[ -f $skel ]]; then
  cat "$skel" >/dev/null || echo "预读模块失败，沿用运行时搜索路径" >&2
fi
ready() { /usr/local/bin/x1e-ane-stat | grep -q "npud .*online pid=$pid .*hmx=1 "; }
# npud 仅在初始化 DSP 失败时返回 2。允许重新打开一次会话，不重复上电。
for attempt in 1 2; do
  /usr/local/bin/x1e-npud &
  pid=$!
  trap 'kill "$pid" 2>/dev/null || true' EXIT
  for ((i=0;i<=30;i++)); do
    kill -0 "$pid" 2>/dev/null || break
    ready && break 2
    ((i < 30)) || fail "Hexagon 服务未就绪"
    sleep 1
  done
  status=0
  wait "$pid" || status=$?
  trap - EXIT
  [[ $attempt == 1 && $status == 2 ]] || fail "Hexagon 服务启动失败，退出码 $status"
  [[ $(sysctl -n debug.x1e_cdsp_pas) == 11 ]] || fail "CDSP 已离线"
  echo "Hexagon 首次初始化失败，重开一次推理会话"
  sleep 1
done

unload() {
  launchctl bootout "system/$1" 2>/dev/null || true
  local n
  for ((n=0;n<50;n++)); do
    launchctl print "system/$1" >/dev/null 2>&1 || return 0
    sleep .1
  done
  return 1
}
temp=/Library/LaunchDaemons/$ane.plist
restore() {
  rm -f "$temp"
  unload "$ane" || true
  for name in aned aneuserd; do
    launchctl bootstrap system "/System/Library/LaunchDaemons/com.apple.$name.plist" 2>/dev/null || true
  done
}
[[ ! -e $temp ]] || fail "已存在独立的 ANE 启动项"
trap 'restore; kill "$pid" 2>/dev/null || true' EXIT
for name in aned aneuserd; do
  unload "com.apple.$name"
done
# launchd 从系统启动项目录读取。注册后立即移走文件，其他内核不会加载它。
install -o root -g wheel -m 644 "$dir/$ane.plist" "$temp"
launchctl bootstrap system "$temp"
rm -f "$temp"
# 先前启动的照片分析服务可能还在使用旧连接。
uid=$(stat -f%u /dev/console)
if ((uid >= 501)); then
  launchctl kickstart -k "gui/$uid/com.apple.mediaanalysisd" || true
fi
echo "Hexagon 已接入本次图形会话"
wait "$pid"
