/*
 * SPDX-License-Identifier: GPL-2.0
 *
 * Module descriptor, which the kernel build generates for every module.
 */

#include "mt8560_kernel.h"

int init_module(void);
void cleanup_module(void);

MODULE_INFO(vermagic, vermagic, VERMAGIC_STRING);

struct module __this_module
    __attribute__((section(".gnu.linkonce.this_module"))) = {
    .name = "sacd_read",
    .init = init_module,
    .exit = cleanup_module,
};

static const char __module_depends[] __used
    __attribute__((section(".modinfo"))) = "depends=";
