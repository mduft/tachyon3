/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

#define LINE_SIZE 128

static int equal(char const* a, char const* b) {
    while(*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static int space(char c) {
    return c == ' ' || c == '\t';
}

static int write_text(char const* text) {
    if(uconsole_write(text) == IpcOk)
        return 1;
    ulog("error: shell console output failed\n");
    return 0;
}

static int execute(char* line) {
    while(space(*line))
        ++line;
    if(!*line)
        return 1;
    char* args = line;
    while(*args && !space(*args))
        ++args;
    if(*args) {
        *args++ = 0;
        while(space(*args))
            ++args;
    }
    if(equal(line, "echo"))
        return write_text(args) && write_text("\n") ? 1 : -1;
    if(equal(line, "ls")) {
        char path[LINE_SIZE + 4];
        if(!*args)
            args = "/rd";
        if(*args == '/') {
            for(unsigned int i = 0; (path[i] = args[i]); ++i) {}
        } else {
            path[0] = '/'; path[1] = 'r'; path[2] = 'd'; path[3] = '/';
            for(unsigned int i = 0; (path[i + 4] = args[i]); ++i) {}
        }
        for(uapi_word_t index = 0;; ++index) {
            char name[IPC_NAME_MAX + 1];
            ipc_status_t status = uvfs_list(path, index, name);
            if(status == IpcEndOfDirectory)
                return 1;
            if(status != IpcOk)
                return write_text("shell: cannot list directory\n") ? 1 : -1;
            if(!write_text(name) || !write_text("\n"))
                return -1;
        }
    }
    if(*args)
        return write_text("shell: arguments are not supported\n") ? 1 : -1;
    if(equal(line, "exit"))
        return 0;
    if(equal(line, "shutdown") || equal(line, "reboot")) {
        if(upower_request(equal(line, "reboot")) != IpcOk)
            return write_text("shell: power operation unavailable\n") ? 1 : -1;
        return 0;
    }
    uapi_word_t pid;
    uapi_word_t grants[] = { IpcEndpointLog, IpcEndpointTime, IpcEndpointConsole, IpcEndpointVfs };
    ipc_status_t status = uprocess_start_with_services(line, grants, 4, &pid);
    if(status != IpcOk)
        return write_text("shell: cannot start application\n") ? 1 : -1;
    if(uprocess_wait(pid) != IpcOk)
        return write_text("shell: cannot wait for application\n") ? 1 : -1;
    return 1;
}

int main(void) {
    char line[LINE_SIZE];
    for(;;) {
        if(!write_text("tachyon> "))
            return 1;
        unsigned int length = 0;
        int too_long = 0;
        int input_lost = 0;
        for(;;) {
            char ch;
            ipc_status_t status = uconsole_read(&ch);
            if(status == IpcNoResources) {
                input_lost = 1;
                continue;
            }
            if(status != IpcOk) {
                write_text("\nshell: console input failed\n");
                return 1;
            }
            if(ch == '\n' || ch == '\r') {
                if(!write_text("\n"))
                    return 1;
                break;
            }
            if(ch == '\b') {
                if(length && !too_long && !input_lost) {
                    --length;
                    if(!write_text("\b"))
                        return 1;
                }
            } else if(ch >= ' ' && ch <= '~') {
                if(length == LINE_SIZE - 1) {
                    too_long = 1;
                } else if(!too_long && !input_lost) {
                    char output[] = { ch, 0 };
                    line[length++] = ch;
                    if(!write_text(output))
                        return 1;
                }
            }
        }
        if(too_long || input_lost) {
            if(!write_text(input_lost ? "shell: input overflow\n" : "shell: line too long\n"))
                return 1;
            continue;
        }
        line[length] = 0;
        int result = execute(line);
        if(result <= 0)
            return result < 0;
    }
}
