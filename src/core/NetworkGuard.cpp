// SPDX-License-Identifier: MIT
#include "core/NetworkGuard.hpp"

#include <array>
#include <cerrno>
#include <cstddef>

#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>

namespace fezbeky
{

bool NetworkGuard::install()
{
    constexpr auto kArch = static_cast<__u32>(offsetof(seccomp_data, arch));
    constexpr auto kNumber = static_cast<__u32>(offsetof(seccomp_data, nr));
    // Low half of the first argument (little-endian): the socket's address family.
    constexpr auto kFamily = static_cast<__u32>(offsetof(seccomp_data, args));
    constexpr __u32 kX32Bit = 0x40000000;
    constexpr __u32 kDeny = SECCOMP_RET_ERRNO | EACCES;

    // Jump offsets count instructions after the current one.
    std::array filter{
        sock_filter BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kArch),
        // 32-bit system calls have other numbers, so refuse them instead of missing some.
        sock_filter BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 0, 8),
        sock_filter BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kNumber),
        sock_filter BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, kX32Bit, 6, 0),
        // io_uring can open sockets without calling socket().
        sock_filter BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_io_uring_setup, 5, 0),
        sock_filter BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_socket, 0, 3),
        sock_filter BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kFamily),
        sock_filter BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 1, 0),
        // Netlink only talks to the local kernel; udev and drive monitoring use it.
        sock_filter BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_NETLINK, 0, 1),
        sock_filter BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        sock_filter BPF_STMT(BPF_RET | BPF_K, kDeny),
    };
    const sock_fprog program{static_cast<unsigned short>(filter.size()), filter.data()};

    return prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 &&
           prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}

} // namespace fezbeky
