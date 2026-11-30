/*
 * Copyright (C) 2018 Alyssa Rosenzweig
 * SPDX-License-Identifier: MIT
 */

#ifndef PAN_PUBLIC_H
#define PAN_PUBLIC_H

#ifdef __cplusplus
extern "C" {
#endif

struct pipe_screen;
struct pipe_screen_config;
struct renderonly;
struct pan_kmod_dev;

struct pipe_screen *
panfrost_create_screen(int fd, const struct pipe_screen_config *config,
                       struct renderonly *ro);

struct pipe_screen *
panfrost_create_screen_kmod(struct pan_kmod_dev *kmod_dev,
                            const struct pipe_screen_config *config);

#ifdef __cplusplus
}
#endif

#endif
