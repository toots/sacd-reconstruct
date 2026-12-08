/*
 * SPDX-License-Identifier: GPL-2.0
 *
 * The part of the Linux kernel interface that sacd_read uses, for the
 * kernels it is built for, so that the module builds without a kernel tree.
 * KERNEL_3_10 selects Linux 3.10.26, KERNEL_2_6_35 the 2.6.35 of the Mediatek
 * players; the default is Linux 2.6.27. The Makefile passes the layout of
 * struct module.
 */
#ifndef SACD_READ_KERNEL_H
#define SACD_READ_KERNEL_H

#define NULL ((void *)0)

#define inline inline __attribute__((always_inline))

typedef unsigned short u16;
typedef unsigned long long u64;
typedef unsigned int size_t;
typedef int ssize_t;
typedef long long loff_t;
typedef unsigned gfp_t;
typedef unsigned int uint;

typedef unsigned char UINT8;
typedef unsigned short UINT16;
typedef unsigned int UINT32;
typedef int INT32;
typedef UINT8 BOOL;

#define ENOMEM 12
#define EFAULT 14
#define ENODEV 19
#define EINVAL 22

#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) ((x) >= (unsigned long)-MAX_ERRNO)
static inline long IS_ERR(const void *ptr)
{
    return IS_ERR_VALUE((unsigned long)ptr);
}

#define __used __attribute__((__used__))
#define __init __attribute__((__section__(".init.text"))) \
               __attribute__((__cold__))
#define __exit __attribute__((__section__(".exit.text"))) \
               __attribute__((__cold__))

#ifdef KERNEL_3_10
#define KERN_ALERT "\001" "1"
#else
#define KERN_ALERT "<1>"
#endif
int printk(const char *fmt, ...)
    __attribute__((format(printf, 1, 2))) __attribute__((__cold__));
unsigned long kallsyms_lookup_name(const char *name);

extern void *memset(void *, int, size_t);
extern void __memzero(void *ptr, size_t n);
#define memset(p, v, n) ({ if ((n) != 0) __memzero((p), (n)); (p); })

#define _IOC(dir, type, nr, size) \
    (((dir) << 30) | ((type) << 8) | (nr) | ((size) << 16))
#define _IOW(type, nr, size) _IOC(1U, (type), (nr), sizeof(size))

#define __GFP_DMA    0x01u
#define __GFP_HIGH   0x20u
#define __GFP_REPEAT 0x400u
#define GFP_ATOMIC   __GFP_HIGH

extern void *__kmalloc(size_t size, gfp_t flags);
extern void kfree(const void *);
static inline void *kmalloc(size_t size, gfp_t flags)
{
    return __kmalloc(size, flags);
}

struct thread_info {
    unsigned long flags;
    int preempt_count;
    unsigned long addr_limit;
};

static inline struct thread_info *current_thread_info(void)
    __attribute__((__const__));
static inline struct thread_info *current_thread_info(void)
{
    register unsigned long sp asm("sp");
    return (struct thread_info *)(sp & ~(8192 - 1));
}

#define __range_ok(addr, size) ({ \
    unsigned long flag, sum; \
    __asm__("adds %1, %2, %3; sbcccs %1, %1, %0; movcc %0, #0" \
            : "=&r" (flag), "=&r" (sum) \
            : "r" (addr), "Ir" (size), \
              "0" (current_thread_info()->addr_limit) \
            : "cc"); \
    flag; })

extern unsigned long __copy_from_user(void *to, const void *from,
                                      unsigned long n);
extern unsigned long __copy_to_user(void *to, const void *from,
                                    unsigned long n);

static inline unsigned long copy_from_user(void *to, const void *from,
                                           unsigned long n)
{
    if (__range_ok(from, n) == 0)
        n = __copy_from_user(to, from, n);
    else
        memset(to, 0, n);
    return n;
}

static inline unsigned long copy_to_user(void *to, const void *from,
                                         unsigned long n)
{
    if (__range_ok(to, n) == 0)
        n = __copy_to_user(to, from, n);
    return n;
}

struct list_head {
    struct list_head *next, *prev;
};

struct module {
    int state;
    struct list_head list;
    char name[60];
    char opaque1[MODULE_INIT_OFFSET - 72];
    int (*init)(void);
    char opaque2[MODULE_EXIT_OFFSET - MODULE_INIT_OFFSET - 4];
    void (*exit)(void);
    char opaque3[MODULE_SIZE - MODULE_EXIT_OFFSET - 4];
} __attribute__((aligned(MODULE_ALIGNMENT)));
extern struct module __this_module;
#define THIS_MODULE (&__this_module)

struct file;
struct inode;
struct device;

struct file_operations {
    struct module *owner;
    void *before_ioctl[7];
#ifdef KERNEL_3_10
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    void *before_open[2];
#else
    int (*ioctl)(struct inode *, struct file *, unsigned int, unsigned long);
    void *before_open[3];
#endif
    int (*open)(struct inode *, struct file *);
    void *flush;
    int (*release)(struct inode *, struct file *);
#if defined(KERNEL_3_10)
    void *after_release[15];
#elif defined(KERNEL_2_6_35)
    void *after_release[13];
#else
    void *after_release[14];
#endif
};

struct miscdevice {
    int minor;
    const char *name;
    const struct file_operations *fops;
    struct list_head list;
    struct device *parent;
    struct device *this_device;
#if defined(KERNEL_3_10) || defined(KERNEL_2_6_35)
    const char *nodename;
    unsigned short mode;
#endif
};
extern int misc_register(struct miscdevice *misc);
extern int misc_deregister(struct miscdevice *misc);

#define __stringify_1(x) #x
#define __stringify(x) __stringify_1(x)
#define ___cat(a, b) a##b
#define __cat(a, b) ___cat(a, b)
#ifdef KERNEL_3_10
#define MODULE_INFO(tag, name, info) \
    static const char __cat(__cat(__UNIQUE_ID_, name), __COUNTER__)[] __used \
        __attribute__((section(".modinfo"), unused, aligned(1))) = \
        #tag "=" info
#define __MOD(name) name
#else
#define MODULE_INFO(tag, name, info) \
    static const char __cat(name, __LINE__)[] __used \
        __attribute__((section(".modinfo"), unused)) = #tag "=" info
#define __MOD(name) __mod_##name
#endif
#define MODULE_LICENSE(text)     MODULE_INFO(license, __MOD(license), text)
#define MODULE_AUTHOR(text)      MODULE_INFO(author, __MOD(author), text)
#define MODULE_DESCRIPTION(text) MODULE_INFO(description, __MOD(description), text)
#define MODULE_VERSION(text)     MODULE_INFO(version, __MOD(version), text)
#define MODULE_PARM_DESC(name, desc) \
    MODULE_INFO(parm, __MOD(name), #name ":" desc)

#ifdef KERNEL_3_10
struct kernel_param_ops;
struct kernel_param {
    const char *name;
    const struct kernel_param_ops *ops;
    u16 perm;
    short level;
    void *arg;
};
extern struct kernel_param_ops param_ops_int, param_ops_uint;

#define module_param(name, type, perm) \
    static const char __param_str_##name[] = #name; \
    static struct kernel_param const __param_##name __used \
        __attribute__((unused, __section__("__param"), \
                       aligned(sizeof(void *)))) = { \
        __param_str_##name, &param_ops_##type, perm, -1, &name }; \
    MODULE_INFO(parmtype, name##type, #name ":" #type)
#else
struct kernel_param;
typedef int (*param_set_fn)(const char *val, struct kernel_param *kp);
typedef int (*param_get_fn)(char *buffer, struct kernel_param *kp);

struct kernel_param {
    const char *name;
#ifdef KERNEL_2_6_35
    u16 perm;
    u16 flags;
#define PARAM_FLAGS 0,
#else
    unsigned int perm;
#define PARAM_FLAGS
#endif
    param_set_fn set;
    param_get_fn get;
    void *arg;
};
extern int param_set_int(const char *val, struct kernel_param *kp);
extern int param_get_int(char *buffer, struct kernel_param *kp);
extern int param_set_uint(const char *val, struct kernel_param *kp);
extern int param_get_uint(char *buffer, struct kernel_param *kp);

#define module_param(name, type, perm) \
    static const char __param_str_##name[] = #name; \
    static struct kernel_param const __param_##name __used \
        __attribute__((unused, __section__("__param"), \
                       aligned(sizeof(void *)))) = { \
        __param_str_##name, perm, PARAM_FLAGS param_set_##type, \
        param_get_##type, &name }; \
    MODULE_INFO(parmtype, __mod_##name##type, #name ":" #type)
#endif

#define module_init(fn) \
    int init_module(void) __attribute__((alias(#fn)))
#define module_exit(fn) \
    void cleanup_module(void) __attribute__((alias(#fn)))

#endif
