/*
 * SPDX-License-Identifier: GPL-2.0
 *
 * Version 3.5.5 of the misc device bridging user space to the SACD
 * functions of the Mediatek MT85xx player firmware, as embedded in
 * sacd_extract_95 (Linux 2.6.27) and sacd_extract_6700 (Linux 3.10.26).
 */

#include "kernel.h"

#define MODNAME "SACDREAD"
#define VERSION "3.5.5"

#define SACD_RAW_SECTOR_SIZE 2064
#define SACD_SECTOR_SIZE     2048
#define SACD_SECTOR_HEADER   12
#define MAX_SECTORS          128
#ifdef KERNEL_3_10
#define DEFAULT_BUFSIZE      MAX_SECTORS
#else
#define DEFAULT_BUFSIZE      8
#endif

#define CPSA_COMP_SOURCE     363
#define CPSA_COMP_SINK       360
#define CPSA_CPS_MODE_SACD   64
#define CPSAR_CONNECTED      0x68000000
#define CPSA_NO_HANDLE       0xffffffff

typedef struct _X_CPSA_SACCTRL_INFO_T {
    BOOL fgEnable;
    UINT8 u1Reserved1;
    UINT8 u1Reserved2;
    UINT8 u1Reserved3;
} X_CPSA_SACCTRL_INFO_T;

typedef struct _IOCTL_SACD_COMMAND {
    INT32 i4Result;
    UINT32 u4Offset;
    UINT32 u4Sectors;
    UINT8 *pu1Buf;
} IOCTL_SACD_COMMAND;

#define SACD_IOC_MAGIC   'S'
#define SACD_IOC_INIT    _IOW(SACD_IOC_MAGIC, 1, IOCTL_SACD_COMMAND)
#define SACD_IOC_AUTH    _IOW(SACD_IOC_MAGIC, 2, IOCTL_SACD_COMMAND)
#define SACD_IOC_READ    _IOW(SACD_IOC_MAGIC, 3, IOCTL_SACD_COMMAND)
#define SACD_IOC_DECRYPT _IOW(SACD_IOC_MAGIC, 4, IOCTL_SACD_COMMAND)
#define SACD_IOC_UNINIT  _IOW(SACD_IOC_MAGIC, 5, IOCTL_SACD_COMMAND)
#define SACD_IOC_DISC    _IOW(SACD_IOC_MAGIC, 6, IOCTL_SACD_COMMAND)
#define SACD_IOC_SACD    _IOW(SACD_IOC_MAGIC, 7, IOCTL_SACD_COMMAND)
#ifdef KERNEL_2_6_35
/* u4Offset 1 turns off the bdpdrv thread that resets the player when bdpprog
 * stops answering, 0 turns it back on. */
#define SACD_IOC_MONITOR _IOW(SACD_IOC_MAGIC, 8, IOCTL_SACD_COMMAND)
#endif

static int minor = 201;
module_param(minor, int, 0664);
static int compid = COMPID;
module_param(compid, int, 0664);
static uint bufsize = DEFAULT_BUFSIZE;
module_param(bufsize, uint, 0664);
static int printe;
module_param(printe, int, 0664);

static int sacd_read_open(struct inode *n, struct file *f);
#ifdef KERNEL_2_6_35
static int sacd_read_set_monitor(UINT32 disabled)
{
    void (*set_status)(int) =
        (void *)kallsyms_lookup_name("_ifcon_set_bdpprog_monitor_status");

    if (!set_status)
        return -ENODEV;
    set_status(disabled != 0);
    return 0;
}
#endif
static int sacd_read_release(struct inode *n, struct file *f);
#ifdef KERNEL_3_10
static long sacd_read_ioctl(struct file *f, unsigned int cmd,
                            unsigned long arg);
#else
static int sacd_read_ioctl(struct inode *n, struct file *f, unsigned int cmd,
                           unsigned long arg);
#endif

static struct file_operations struct_fops = {
    .owner   = THIS_MODULE,
#ifdef KERNEL_3_10
    .unlocked_ioctl = sacd_read_ioctl,
#else
    .ioctl   = sacd_read_ioctl,
#endif
    .open    = sacd_read_open,
    .release = sacd_read_release,
};

static struct miscdevice sacdread_miscdevice = {
    .minor = 255,
    .name  = MODNAME,
    .fops  = &struct_fops,
};

UINT32 (*pu4CPSA_Inst_GetInstHandleFromCompId)(UINT16);
INT32 (*p_i4CPSA_Inst_Decrypt)(UINT32, void *, void *, UINT32);
INT32 (*pi4CPSA_Inst_SetSACDControl)(UINT32, X_CPSA_SACCTRL_INFO_T *);
INT32 (*p_SACDCLI_TestPhy)(void);
void (*pvSacdDecryptEnable)(BOOL);
INT32 (*pi4CPSA_Inst_CPSMode_Ctrl)(UINT32, UINT32, BOOL);
INT32 (*pi4CPSA_Inst_Disconnect)(UINT16, UINT16, UINT16, UINT16);
INT32 (*pi4CPSA_Inst_Connect)(UINT16, UINT16, UINT16, UINT16);
static UINT8 *pBufKernel;
INT32 (*p_IDECLI_OddRead)(UINT32, UINT32, UINT8 *, UINT32, BOOL);
static UINT8 *pvSrcSa;
static UINT8 *DecBuf;
INT32 (*p_IDECLI_OddTestUnitReadyLoop)(UINT32, UINT32 *);
INT32 (*p_IDECLI_OddGetProfile)(UINT32 *);

static int sacd_read_open(struct inode *n, struct file *f)
{
    return 0;
}

static int sacd_read_release(struct inode *n, struct file *f)
{
    return 0;
}

unsigned long kallsyms_lookup_name_diag(const char *name)
{
    return kallsyms_lookup_name(name);
}

INT32 sacd_read_decrypt(UINT16 u2CompId, void *pvSrc, void *pvDst,
                        UINT32 u4Len)
{
    UINT32 u4Handle = pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId);

    if (u4Handle == CPSA_NO_HANDLE)
        return -1;
    return p_i4CPSA_Inst_Decrypt(u4Handle, pvSrc, pvDst, u4Len);
}

INT32 sacd_read_CmdSetCtrl(UINT16 u2CompId)
{
    X_CPSA_SACCTRL_INFO_T t_ctl;
    INT32 i4Done;
    UINT32 u4Handle = pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId);

    if (u4Handle == CPSA_NO_HANDLE)
        return -1;

    t_ctl.fgEnable = 1;
    t_ctl.u1Reserved3 = 0;
    t_ctl.u1Reserved2 = 0;
    t_ctl.u1Reserved1 = 0;
    i4Done = pi4CPSA_Inst_SetSACDControl(u4Handle, &t_ctl);
    if (i4Done < 0) {
        printk(KERN_ALERT "[%s] i4CPSA_Inst_SetSACDControl failed:%d\n",
               MODNAME, i4Done);
        return i4Done;
    }

    i4Done = p_SACDCLI_TestPhy();
    if (i4Done == 0)
        pvSacdDecryptEnable(1);
    return i4Done;
}

INT32 sacd_read_CmdDisable(UINT16 u2CompId)
{
    UINT32 u4Handle = pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId);

    if (u4Handle == CPSA_NO_HANDLE)
        return -1;

    pvSacdDecryptEnable(0);
    pi4CPSA_Inst_CPSMode_Ctrl(u4Handle, CPSA_CPS_MODE_SACD, 0);
    return pi4CPSA_Inst_Disconnect(CPSA_COMP_SOURCE, u2CompId, CPSA_COMP_SINK,
                                   u2CompId);
}

INT32 sacd_read_CmdEnable(UINT16 u2CompId)
{
    UINT32 u4Handle;
    INT32 i4Done;

    i4Done = pi4CPSA_Inst_Connect(CPSA_COMP_SOURCE, u2CompId, CPSA_COMP_SINK,
                                  u2CompId);
    if (i4Done != CPSAR_CONNECTED)
        return i4Done;

    u4Handle = pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId);
    if (u4Handle == CPSA_NO_HANDLE)
        return -1;
    return pi4CPSA_Inst_CPSMode_Ctrl(u4Handle, CPSA_CPS_MODE_SACD, 1);
}

#ifdef KERNEL_3_10
static long sacd_read_ioctl(struct file *f, unsigned int cmd,
                            unsigned long arg)
#else
static int sacd_read_ioctl(struct inode *n, struct file *f, unsigned int cmd,
                           unsigned long arg)
#endif
{
    IOCTL_SACD_COMMAND t_cmd;
    UINT32 u4Done = 0, u4Count = 0, u4Len = 0;
    UINT32 u4Full, u4Rest;
    INT32 i4Done = -1;
    UINT32 i;
    int ret = 0;

    memset(&t_cmd, 0, sizeof(t_cmd));
    t_cmd.i4Result = -1;

    switch (cmd) {
    case SACD_IOC_INIT:
        t_cmd.i4Result = sacd_read_CmdEnable(compid);
        break;

    case SACD_IOC_AUTH:
        t_cmd.i4Result = sacd_read_CmdSetCtrl(compid);
        break;

    case SACD_IOC_READ:
        /* The two originals differ here, in form only. */
#ifdef KERNEL_3_10
        u4Len = copy_from_user(&t_cmd, (void *)arg, sizeof(t_cmd));
        if (u4Len) {
#else
        if (copy_from_user(&t_cmd, (void *)arg, sizeof(t_cmd))) {
#endif
            t_cmd.u4Sectors = 0;
            ret = -EFAULT;
            break;
        }
        if (t_cmd.u4Sectors > MAX_SECTORS)
            t_cmd.u4Sectors = MAX_SECTORS;
        if (t_cmd.u4Sectors == 0)
            break;

        u4Rest = t_cmd.u4Sectors % bufsize;
        u4Full = t_cmd.u4Sectors / bufsize;
        if (!pBufKernel) {
            ret = -ENOMEM;
            break;
        }

        do {
            if (u4Full) {
                u4Count = bufsize;
                u4Len = u4Count * SACD_RAW_SECTOR_SIZE;
            } else if (u4Rest) {
                u4Count = u4Rest;
                u4Len = u4Rest * SACD_RAW_SECTOR_SIZE;
            }
            if (p_IDECLI_OddRead(t_cmd.u4Offset + u4Done, u4Count, pBufKernel,
                                 u4Len, 1)) {
                ret = -1;
                goto read_done;
            }
            if (u4Len) {
                if (copy_to_user(t_cmd.pu1Buf + ret, pBufKernel, u4Len)) {
                    ret = -EFAULT;
                    goto read_done;
                }
                ret += u4Len;
            }
            if (u4Full) {
                u4Full--;
                u4Done += bufsize;
            } else {
                u4Done += u4Rest;
            }
        } while (u4Done < t_cmd.u4Sectors);
        ret = 0;

read_done:
        t_cmd.u4Sectors = u4Done;
        t_cmd.i4Result = ret;
        break;

    case SACD_IOC_DECRYPT:
        if (copy_from_user(&t_cmd, (void *)arg, sizeof(t_cmd))) {
            t_cmd.u4Sectors = 0;
            ret = -EFAULT;
            break;
        }
        if (t_cmd.u4Sectors > MAX_SECTORS)
            t_cmd.u4Sectors = MAX_SECTORS;
        if (t_cmd.u4Sectors == 0)
            break;
        if (!pvSrcSa || !DecBuf) {
            ret = -ENOMEM;
            break;
        }

        for (i = 0; i < t_cmd.u4Sectors; i++) {
            if (copy_from_user(pvSrcSa, t_cmd.pu1Buf + ret,
                               SACD_RAW_SECTOR_SIZE)) {
                ret = -EFAULT;
                goto decrypt_done;
            }
            i4Done = sacd_read_decrypt(compid, pvSrcSa, DecBuf,
                                       SACD_RAW_SECTOR_SIZE);
            if (i4Done < 0) {
                printk(KERN_ALERT "[%s] DECRYPT. Failed to decrypt ! "
                       "sacd_read_decrypt returned:0x%08x \n", MODNAME,
                       i4Done);
                ret = -1;
                goto decrypt_done;
            }
            if (copy_to_user(t_cmd.pu1Buf + i * SACD_SECTOR_SIZE,
                             DecBuf + SACD_SECTOR_HEADER, SACD_SECTOR_SIZE)) {
                ret = -EFAULT;
                goto decrypt_done;
            }
            ret += SACD_RAW_SECTOR_SIZE;
        }
        ret = 0;

decrypt_done:
        t_cmd.i4Result = i4Done;
        t_cmd.u4Sectors = i;
        break;

    case SACD_IOC_UNINIT:
        t_cmd.i4Result = sacd_read_CmdDisable(compid);
        break;

    case SACD_IOC_DISC:
        t_cmd.i4Result = 0;
        break;

    case SACD_IOC_SACD:
        t_cmd.i4Result = 0;
        break;

#ifdef KERNEL_2_6_35
    case SACD_IOC_MONITOR:
        if (copy_from_user(&t_cmd, (void *)arg, sizeof(t_cmd)))
            ret = -EFAULT;
        else
            ret = sacd_read_set_monitor(t_cmd.u4Offset);
        t_cmd.i4Result = 0;
        break;
#endif

    default:
        ret = -EINVAL;
        break;
    }

    if (ret)
        t_cmd.i4Result = -1;
    if (copy_to_user((void *)arg, &t_cmd, sizeof(t_cmd)))
        ret = -EFAULT;
    return ret;
}

static int __init sacd_read_init_fc(void)
{
    int ret = 0;
    int **ppdisable_print;

    if (minor)
        sacdread_miscdevice.minor = minor;
    if (bufsize > MAX_SECTORS)
        bufsize = MAX_SECTORS;

    ppdisable_print = (int **)kallsyms_lookup_name("__ksymtab_disable_print");
    if (ppdisable_print) {
        if (printe == 1) {
            if (**ppdisable_print != 0)
                **ppdisable_print = 0;
        } else {
            if (**ppdisable_print != 1)
                **ppdisable_print = 1;
        }
    }

    printk(KERN_ALERT "[%s] ver = %s\n", MODNAME, VERSION);

#define LOOKUP(pointer, name) \
    if (!(pointer = (void *)kallsyms_lookup_name(name))) \
        ret = -EFAULT
    LOOKUP(pu4CPSA_Inst_GetInstHandleFromCompId,
           "u4CPSA_Inst_GetInstHandleFromCompId");
    LOOKUP(pi4CPSA_Inst_CPSMode_Ctrl, "i4CPSA_Inst_CPSMode_Ctrl");
    LOOKUP(p_IDECLI_OddRead, "_IDECLI_OddRead");
    LOOKUP(p_i4CPSA_Inst_Decrypt, "_i4CPSA_Inst_Decrypt");
    LOOKUP(pi4CPSA_Inst_SetSACDControl, "i4CPSA_Inst_SetSACDControl");
    LOOKUP(pi4CPSA_Inst_Connect, "i4CPSA_Inst_Connect");
    LOOKUP(pi4CPSA_Inst_Disconnect, "i4CPSA_Inst_Disconnect");
    LOOKUP(pvSacdDecryptEnable, "vSacdDecryptEnable");
    LOOKUP(p_SACDCLI_TestPhy, "_SACDCLI_TestPhy");
    LOOKUP(p_IDECLI_OddTestUnitReadyLoop, "_IDECLI_OddTestUnitReadyLoop");
    LOOKUP(p_IDECLI_OddGetProfile, "_IDECLI_OddGetProfile");
    if (ret) {
        printk(KERN_ALERT "[%s] Error: missing functions!! Module cannot be "
               "loaded.\n", MODNAME);
        return -ENODEV;
    }

    if (pu4CPSA_Inst_GetInstHandleFromCompId(compid) != CPSA_NO_HANDLE)
        return -EINVAL;

    ret = misc_register(&sacdread_miscdevice);
    if (ret) {
        printk(KERN_ALERT "[%s] Unable to register misc device\n", MODNAME);
        return -EINVAL;
    }

    pBufKernel = kmalloc(bufsize * SACD_RAW_SECTOR_SIZE,
                         GFP_ATOMIC | __GFP_REPEAT);
    if (IS_ERR(pBufKernel) || !pBufKernel)
        goto no_read_buffer;
    DecBuf = kmalloc(4096, GFP_ATOMIC | __GFP_REPEAT | __GFP_DMA);
    if (IS_ERR(DecBuf) || !DecBuf)
        goto no_decrypt_buffer;
    pvSrcSa = kmalloc(4096, GFP_ATOMIC | __GFP_REPEAT | __GFP_DMA);
    if (IS_ERR(pvSrcSa) || !pvSrcSa)
        goto no_source_buffer;
    return ret;

no_source_buffer:
    if (DecBuf)
        kfree(DecBuf);
no_decrypt_buffer:
    if (pBufKernel)
        kfree(pBufKernel);
no_read_buffer:
    misc_deregister(&sacdread_miscdevice);
    return -ENOMEM;
}

static void __exit sacd_read_exit_fc(void)
{
    if (pBufKernel)
        kfree(pBufKernel);
    if (DecBuf)
        kfree(DecBuf);
    if (pvSrcSa)
        kfree(pvSrcSa);
    misc_deregister(&sacdread_miscdevice);
}

module_init(sacd_read_init_fc);
module_exit(sacd_read_exit_fc);

MODULE_LICENSE("Dual BSD/GPL");
MODULE_AUTHOR("Symf");
MODULE_DESCRIPTION("Created for testing, research & educational purpose only");
MODULE_PARM_DESC(minor, "minor:Minor number of device (int). default=201");
MODULE_PARM_DESC(compid, "compid:GCPU Compute ID (0-3) (int). default=1");
MODULE_PARM_DESC(bufsize, "bufsize:Number of PSN in read buffer (1-128) (uint). default=128");
MODULE_PARM_DESC(printe, "printe:Print enable (0-1) (int). default=0");
MODULE_VERSION(VERSION);
