/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once
#include <uapi_abi.h>

uapi_desc_t const* udesc_get(void);
ipc_status_t ulog(char const* message);
uapi_word_t uprocess_id(void);
/** Microseconds elapsed according to the kernel's uptime clock. */
ipc_status_t uuptime(uapi_word_t* result);
/** Start a bundle; available only to processes granted the process endpoint. */
ipc_status_t uprocess_start(char const* name, uapi_word_t* pid);
/** Wait until no other user process remains. */
ipc_status_t uprocess_wait_others(void);

/** Names are bootstrap rendezvous, not an authorization mechanism. */
ipc_status_t uipc_create(char const* name, uapi_word_t* handle);
ipc_status_t uipc_open(char const* name, uapi_word_t* handle);
ipc_status_t uipc_send(uapi_word_t handle, ipc_message_t const* message, uapi_word_t flags);
ipc_status_t uipc_recv(uapi_word_t handle, ipc_message_t* message, uapi_word_t flags);
ipc_status_t uipc_close(uapi_word_t handle);
