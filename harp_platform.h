#pragma once

#ifndef HARP_BUILD_LINUX
#include "../../userlib.h"
#else

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define KEY_ARROW_UP 0x01
#define KEY_ARROW_DOWN 0x02
#define KEY_ARROW_LEFT 0x03
#define KEY_ARROW_RIGHT 0x04
#define ZEN_POWER_BATTERY 0x1u
#define ZEN_POWER_AC 0x2u
#define ZEN_POWER_CHARGING 0x4u
#define ZEN_POWER_NET 0x8u
#define ZEN_FIONREAD FIONREAD

typedef struct { uint64_t addr, width, height; uint8_t bpp; uint32_t pitch; } fb_info_t;
typedef struct { uint64_t pid; char name[64]; } task_info_t;
typedef struct { uint32_t flags; int32_t percent; uint32_t reserved[2]; } zen_powerinfo_t;
typedef struct { uint64_t addr, size; } shm_info_t;
typedef struct { int slot; } socket_file_t;

int zen_fbinfo(fb_info_t *fb);
int harp_x_modal(void);
void harp_x_unmodal(int *unused);
int harp_linux_auth(const char *user);
void harp_linux_elevate(const char *cmd);
void harp_linux_copy(const char *text);
const char *harp_linux_root(void);
void harp_linux_open(const char *what, const char *arg);
FILE *harp_x_apps(void);
void harp_x_icon(const char *name, char *path, size_t n);
int harp_linux_input(int *kbd_fd, int *mouse_fd);
void harp_linux_pump(void);
int zen_spawn(const char *path, char *const argv[]);

static inline int zen_ioctl(int fd, unsigned long req, void *arg) { return ioctl(fd, req, arg); }
static inline int zen_fbclaim(void) { return 0; }
static inline int zen_kill(int pid, int sig) { return kill(pid, sig); }
static inline int zen_list_tasks(task_info_t *t, uint32_t max) { (void)t; (void)max; return 0; }
int zen_powerinfo(zen_powerinfo_t *p);
int zen_power(int restart);
static inline int zen_set_focus(uint64_t pid) { (void)pid; return 0; }
static inline void zen_sleep_ms(uint64_t ms) { usleep(ms * 1000); }
static inline void zen_reboot(void) { zen_power(1); exit(0); }
static inline void zen_shutdown(void) { zen_power(0); exit(0); }
static inline int zen_shm_open(const char *n, shm_info_t *i) { (void)n; (void)i; return -1; }
static inline int zen_shm_close(const char *n) { (void)n; return 0; }
static inline int socket_create(const char *n) { (void)n; return 0; }
static inline int socket_delete(const char *n) { (void)n; return 0; }
static inline int socket_open(const char *n, socket_file_t **f) { static socket_file_t s; (void)n; *f = &s; return 0; }
static inline int socket_close(socket_file_t *f) { (void)f; return 0; }
static inline uint32_t socket_available(socket_file_t *f) { (void)f; return 0; }
static inline int socket_read(socket_file_t *f, void *b, uint32_t n, uint32_t *got) { (void)f; (void)b; (void)n; if (got) *got = 0; return -1; }
int socket_write(socket_file_t *f, const void *b, uint32_t n);

#endif
