/*
 * SPDX-License-Identifier: GPL-2.0
 *
 * The part of the Linux 2.6.35 kernel interface of Sony's MT8560 players
 * that sacd_read uses, so that the module builds without a kernel tree.
 * Declarations and layouts are those of the tree Sony publishes for the
 * BDP-S190 family, in its single-core MT8560 configuration; verify.sh
 * shows that they compile to the code and data of the original module.
 */
#ifndef MT8560_KERNEL_H
#define MT8560_KERNEL_H

#define NULL ((void *)0)

typedef unsigned short u16;
typedef unsigned long long u64;
typedef unsigned int size_t;
typedef int ssize_t;
typedef long long loff_t;
typedef unsigned short mode_t;
typedef unsigned gfp_t;

typedef unsigned char UINT8;
typedef unsigned short UINT16;
typedef unsigned int UINT32;
typedef int INT32;
typedef UINT8 BOOL;

#define ENOMEM 12
#define EFAULT 14
#define EBUSY  16
#define ENOTTY 25

#define __used __attribute__((__used__))
#define __init __attribute__((__section__(".init.text"))) \
               __attribute__((__cold__)) \
               __attribute__((no_instrument_function))
#define __exit __attribute__((__section__(".exit.text"))) \
               __attribute__((__cold__))

#define KERN_ERR "<3>"
int printk(const char *fmt, ...)
    __attribute__((format(printf, 1, 2))) __attribute__((__cold__));
unsigned long kallsyms_lookup_name(const char *name);

extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern void __memzero(void *ptr, size_t n);

#define _IOC(dir, type, nr, size) \
    (((dir) << 30) | ((type) << 8) | (nr) | ((size) << 16))
#define _IOW(type, nr, size) _IOC(1U, (type), (nr), sizeof(size))
#define _IOC_TYPE(nr)        (((nr) >> 8) & 0xff)

#define GFP_KERNEL 0xd0u

/* A multi-core kernel adds a lock to struct kmem_cache and per-CPU fields to struct module. */
#ifdef CONFIG_SMP
#define KMEM_CACHE_SIZE 140
#define MODULE_EXIT_OFFSET 320
#else
#define KMEM_CACHE_SIZE 132
#define MODULE_EXIT_OFFSET 312
#endif

struct kmem_cache {
    char opaque[KMEM_CACHE_SIZE];
};
extern struct kmem_cache kmalloc_caches[];
void *kmem_cache_alloc(struct kmem_cache *, gfp_t);
void *__kmalloc(size_t size, gfp_t flags);
void kfree(const void *);

/* The kernel's allocation tracing hook, empty in this configuration. */
static inline __attribute__((always_inline)) void
trace_kmalloc(unsigned long call_site)
{
}

/*
 * The allocator serves a constant size from that size's cache; the one
 * constant size here, a raw sector, falls in the 4096-byte cache.
 *
 * The label passed to the tracing hook is kept because taking its address
 * changes the code the compiler generates around the call.
 */
static inline __attribute__((always_inline)) void *kmalloc(size_t size,
                                                           gfp_t flags)
{
    void *ret;

    if (__builtin_constant_p(size) && size > 2048 && size <= 4096) {
        ret = kmem_cache_alloc(&kmalloc_caches[12], flags);
        trace_kmalloc(({ __label__ __here; __here: (unsigned long)&&__here; }));
        return ret;
    }
    return __kmalloc(size, flags);
}

struct thread_info {
    unsigned long flags;
    int preempt_count;
    unsigned long addr_limit;
};

static inline __attribute__((always_inline)) struct thread_info *
current_thread_info(void) __attribute__((__const__));
static inline __attribute__((always_inline)) struct thread_info *
current_thread_info(void)
{
    register unsigned long sp asm("sp");
    return (struct thread_info *)(sp & ~(8192 - 1));
}

/* Zero when [addr, addr + size) lies below the caller's address limit. */
#define __range_ok(addr, size) ({ \
    unsigned long flag, roksum; \
    __asm__("adds %1, %2, %3; sbcccs %1, %1, %0; movcc %0, #0" \
            : "=&r" (flag), "=&r" (roksum) \
            : "r" (addr), "Ir" (size), \
              "0" (current_thread_info()->addr_limit) \
            : "cc"); \
    flag; })

extern unsigned long __attribute__((warn_unused_result))
__copy_from_user(void *to, const void *from, unsigned long n);
extern unsigned long __attribute__((warn_unused_result))
__copy_to_user(void *to, const void *from, unsigned long n);

static inline __attribute__((always_inline)) unsigned long
    __attribute__((warn_unused_result))
copy_from_user(void *to, const void *from, unsigned long n)
{
    if (__range_ok(from, n) == 0)
        n = __copy_from_user(to, from, n);
    else if (n != 0)
        __memzero(to, n);
    return n;
}

static inline __attribute__((always_inline)) unsigned long
    __attribute__((warn_unused_result))
copy_to_user(void *to, const void *from, unsigned long n)
{
    if (__range_ok(to, n) == 0)
        n = __copy_to_user(to, from, n);
    return n;
}

struct list_head {
    struct list_head *next, *prev;
};

/* Only the fields a module sets in its own descriptor are named. */
struct module {
    int state;
    struct list_head list;
    char name[60];
    char opaque1[188 - 72];
    int (*init)(void);
    char opaque2[MODULE_EXIT_OFFSET - 192];
    void (*exit)(void);
    char opaque3[12];
};
extern struct module __this_module;
#define THIS_MODULE (&__this_module)

struct file;
struct inode;
struct kiocb;
struct iovec;
struct poll_table_struct;
struct vm_area_struct;
struct files_struct;
struct file_lock;
struct page;
struct pipe_inode_info;
struct device;
typedef struct files_struct *fl_owner_t;
typedef int (*filldir_t)(void *, const char *, int, loff_t, u64, unsigned);

struct file_operations {
    struct module *owner;
    loff_t (*llseek)(struct file *, loff_t, int);
    ssize_t (*read)(struct file *, char *, size_t, loff_t *);
    ssize_t (*write)(struct file *, const char *, size_t, loff_t *);
    ssize_t (*aio_read)(struct kiocb *, const struct iovec *, unsigned long,
                        loff_t);
    ssize_t (*aio_write)(struct kiocb *, const struct iovec *, unsigned long,
                         loff_t);
    int (*readdir)(struct file *, void *, filldir_t);
    unsigned int (*poll)(struct file *, struct poll_table_struct *);
    int (*ioctl)(struct inode *, struct file *, unsigned int, unsigned long);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    int (*open)(struct inode *, struct file *);
    int (*flush)(struct file *, fl_owner_t id);
    int (*release)(struct inode *, struct file *);
    int (*fsync)(struct file *, int datasync);
    int (*aio_fsync)(struct kiocb *, int datasync);
    int (*fasync)(int, struct file *, int);
    int (*lock)(struct file *, int, struct file_lock *);
    ssize_t (*sendpage)(struct file *, struct page *, int, size_t, loff_t *,
                        int);
    unsigned long (*get_unmapped_area)(struct file *, unsigned long,
                                       unsigned long, unsigned long,
                                       unsigned long);
    int (*check_flags)(int);
    int (*flock)(struct file *, int, struct file_lock *);
    ssize_t (*splice_write)(struct pipe_inode_info *, struct file *, loff_t *,
                            size_t, unsigned int);
    ssize_t (*splice_read)(struct file *, loff_t *, struct pipe_inode_info *,
                           size_t, unsigned int);
    int (*setlease)(struct file *, long, struct file_lock **);
    /* The last two are Mediatek additions to the stock structure. */
    void *readdir_ex;
    void *direct_kr_IO;
};

#define MISC_DYNAMIC_MINOR 255

struct miscdevice {
    int minor;
    const char *name;
    const struct file_operations *fops;
    struct list_head list;
    struct device *parent;
    struct device *this_device;
    const char *nodename;
    mode_t mode;
};
extern int misc_register(struct miscdevice *misc);
extern int misc_deregister(struct miscdevice *misc);

#define MODULE_INFO(tag, name, info) \
    static const char __mod_##name[] __used \
        __attribute__((section(".modinfo"), unused)) = #tag "=" info
#define MODULE_LICENSE(text) MODULE_INFO(license, license, text)
#define MODULE_AUTHOR(text)  MODULE_INFO(author, author, text)
#define MODULE_PARM_DESC(name, desc) \
    MODULE_INFO(parm, parm_##name, #name ":" desc)

struct kernel_param;
typedef int (*param_set_fn)(const char *val, struct kernel_param *kp);
typedef int (*param_get_fn)(char *buffer, struct kernel_param *kp);

struct kernel_param {
    const char *name;
    u16 perm;
    u16 flags;
    param_set_fn set;
    param_get_fn get;
    void *arg;
};
extern int param_set_int(const char *val, struct kernel_param *kp);
extern int param_get_int(char *buffer, struct kernel_param *kp);

#define module_param(name, type, perm) \
    static const char __param_str_##name[] = #name; \
    static struct kernel_param const __param_##name __used \
        __attribute__((unused, __section__("__param"), \
                       aligned(sizeof(void *)))) = { \
        __param_str_##name, perm, 0, param_set_##type, param_get_##type, \
        &name }; \
    MODULE_INFO(parmtype, name##type, #name ":" #type)

#define module_init(fn) \
    int init_module(void) __attribute__((alias(#fn)))
#define module_exit(fn) \
    void cleanup_module(void) __attribute__((alias(#fn)))

#ifdef CONFIG_SMP
#define VERMAGIC_STRING "2.6.35 SMP preempt mod_unload ARMv7 "
#else
#define VERMAGIC_STRING "2.6.35 preempt mod_unload ARMv6 "
#endif

#endif
