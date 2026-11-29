cmd_net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o := clang -Wp,-MD,net/wireguard/crypto/zinc/poly1305/.poly1305-arm64.o.d -nostdinc -isystem /home/av2xn/Masaüstü/r7/kernelinsallah/arr3sx_kernel_sm-n770f/buildtools/samsung-toolchain/clang/host/linux-x86/clang-r349610-jopp/lib64/clang/8.0.8/include -DCOMPAT_VERSION=4 -DCOMPAT_PATCHLEVEL=9 -DCOMPAT_SUBLEVEL=191 -I./net/wireguard/compat/version -I./arch/arm64/include -I./arch/arm64/include/generated/uapi -I./arch/arm64/include/generated  -I./include -I./arch/arm64/include/uapi -I./include/uapi -I./include/generated/uapi -include ./include/linux/kconfig.h -D__KERNEL__ -mlittle-endian -Qunused-arguments -D__ASSEMBLY__ --target=aarch64-linux-gnu --prefix=/home/av2xn/Masaüstü/r7/kernelinsallah/arr3sx_kernel_sm-n770f/buildtools/samsung-toolchain/gcc-cfp/gcc-cfp-jopp-only/aarch64-linux-android-4.9/bin/ --gcc-toolchain=/home/av2xn/Masaüstü/r7/kernelinsallah/arr3sx_kernel_sm-n770f/buildtools/samsung-toolchain/gcc-cfp/gcc-cfp-jopp-only/aarch64-linux-android-4.9 -no-integrated-as -Werror=unknown-warning-option -fno-PIE -DCONFIG_AS_LSE=1 -Wa,-gdwarf-2 -include ./net/wireguard/compat/compat-asm.h   -c -o net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o net/wireguard/crypto/zinc/poly1305/poly1305-arm64.S

source_net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o := net/wireguard/crypto/zinc/poly1305/poly1305-arm64.S

deps_net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o := \
    $(wildcard include/config/kernel/mode/neon.h) \
  net/wireguard/compat/compat-asm.h \
  include/linux/linkage.h \
    $(wildcard include/config/rkp/cfp/jopp.h) \
  include/linux/compiler.h \
    $(wildcard include/config/sparse/rcu/pointer.h) \
    $(wildcard include/config/trace/branch/profiling.h) \
    $(wildcard include/config/profile/all/branches.h) \
    $(wildcard include/config/kasan.h) \
    $(wildcard include/config/enable/must/check.h) \
    $(wildcard include/config/enable/warn/deprecated.h) \
    $(wildcard include/config/kprobes.h) \
  include/linux/stringify.h \
  include/linux/export.h \
    $(wildcard include/config/have/underscore/symbol/prefix.h) \
    $(wildcard include/config/modules.h) \
    $(wildcard include/config/modversions.h) \
    $(wildcard include/config/trim/unused/ksyms.h) \
    $(wildcard include/config/unused/symbols.h) \
  arch/arm64/include/asm/linkage.h \
  net/wireguard/compat/version/linux/version.h \
  include/generated/uapi/linux/version.h \

net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o: $(deps_net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o)

$(deps_net/wireguard/crypto/zinc/poly1305/poly1305-arm64.o):
