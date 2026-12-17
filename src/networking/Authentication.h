#pragma once
#include <libssh/libssh.h>

struct SshAuthApi {
    decltype(&ssh_userauth_password) password = ssh_userauth_password;
    decltype(&ssh_userauth_kbdint) interactive = ssh_userauth_kbdint;
    decltype(&ssh_userauth_kbdint_getnprompts) count = ssh_userauth_kbdint_getnprompts;
    decltype(&ssh_userauth_kbdint_getprompt) prompt = ssh_userauth_kbdint_getprompt;
    decltype(&ssh_userauth_kbdint_setanswer) answer = ssh_userauth_kbdint_setanswer;
    decltype(&ssh_userauth_list) methods = ssh_userauth_list;
};
