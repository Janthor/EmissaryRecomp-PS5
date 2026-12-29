/* FreeBSD's <arpa/inet.h> does not declare sockaddr_in, which the runtime expects of it, as of
 * glibc's. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include_next <arpa/inet.h>
#include <netinet/in.h>
