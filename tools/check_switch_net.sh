#!/bin/bash
# Switch 交叉语法检查:只编译不链接,验证 platform/net_udp.cpp 在
# -fno-rtti -fno-exceptions + libnx bsd 头下可编译。
set -e
cd /mnt/d/WorkSpace/switch-wsl/projects/hero-road-switch
export DEVKITPRO=/opt/devkitpro
GXX="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++"
"$GXX" -std=gnu++17 -fno-rtti -fno-exceptions -D__SWITCH__ -I. \
  -I"$DEVKITPRO/libnx/include" -I"$DEVKITPRO/portlibs/switch/include" \
  -c platform/net_udp.cpp -o /tmp/net_udp.o
"$GXX" -std=gnu++17 -fno-rtti -fno-exceptions -D__SWITCH__ -I. \
  -I"$DEVKITPRO/libnx/include" -I"$DEVKITPRO/portlibs/switch/include" \
  -c game/net_transport.cpp -o /tmp/net_transport.o
"$GXX" -std=gnu++17 -fno-rtti -fno-exceptions -D__SWITCH__ -I. \
  -I"$DEVKITPRO/libnx/include" -I"$DEVKITPRO/portlibs/switch/include" \
  -c game/net_lan.cpp -o /tmp/net_lan.o
"$GXX" -std=gnu++17 -fno-rtti -fno-exceptions -D__SWITCH__ -I. \
  -I"$DEVKITPRO/libnx/include" -I"$DEVKITPRO/portlibs/switch/include" \
  -c game/source_scene.cpp -o /tmp/source_scene.o
echo "SWITCH_SYNTAX_OK"
