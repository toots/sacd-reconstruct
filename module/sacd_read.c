/*
 * SPDX-License-Identifier: GPL-2.0
 *
 * Misc device bridging user space to the SACD functions of the Mediatek
 * MT85xx player firmware, which are resolved by name at load time.
 */

#include "mt8560_kernel.h"
#include "sacd_read.h"

MODULE_LICENSE("GPL");
MODULE_AUTHOR("SYM");

#define MODNAME "SACDREAD"

extern void *x_memset(void *, UINT8, UINT32);

static int minor;
module_param(minor, int, 0);
MODULE_PARM_DESC(minor, "minor number of misc device");

static int compid;
module_param(compid, int, 0);
MODULE_PARM_DESC(compid, "GCPU Compute ID (0-3)");

static int sacd_read_open(struct inode *n, struct file *f);
static int sacd_read_release(struct inode *n, struct file *f);
static int sacd_read_ioctl(struct inode *n, struct file *f, unsigned int cmd,
                           unsigned long arg);

static const struct file_operations sacd_read_fops = {
    .owner   = THIS_MODULE,
    .ioctl   = sacd_read_ioctl,
    .open    = sacd_read_open,
    .release = sacd_read_release,
};

static struct miscdevice sacd_read_dev = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = "sacd_read",
    .fops  = &sacd_read_fops,
};

static INT32 (*pi4CPSA_Inst_CPSMode_Ctrl)(UINT32, UINT32, BOOL);
static INT32 (*p_IDECLI_OddRead)(UINT32, UINT32, UINT8 *, UINT32, BOOL);
static INT32 (*p_i4CPSA_Inst_Decrypt)(void *, UINT32, UINT32, UINT32);
static INT32 (*pi4CPSA_Inst_SetSACDControl)(UINT32, X_CPSA_SACCTRL_INFO_T *);
static UINT32 (*pu4CPSA_Inst_GetInstHandleFromCompId)(UINT16);
static INT32 (*pi4CPSA_Inst_Connect)(UINT16, UINT16, UINT16, UINT16);
static INT32 (*pi4CPSA_Inst_Disconnect)(UINT16, UINT16, UINT16, UINT16);
static void (*pvSacdDecryptEnable)(BOOL);
static INT32 (*p_SACDCLI_TestPhy)(void);
static SACD_VER_T (*peSacdGetVersion)(void);
static INT32 (*p_SACDCLI_FindTag)(void);
static INT32 (*p_IDECLI_OddTestUnitReadyLoop)(UINT32, UINT32 *);
static INT32 (*p_IDECLI_OddGetProfile)(UINT32 *);

static UINT32 **ppdisable_print;

INT32 CPSA_SACDCmdEnable(UINT16 u2CompId)
{
    int i4Done;

    i4Done = pi4CPSA_Inst_Connect(CPSA_COMP_SOURCE, u2CompId, CPSA_COMP_SINK,
                                  u2CompId);
    if (i4Done < 0) {
        printk("[%s]i4CPSA_Inst_Connect Fail:%d\n", MODNAME, i4Done);
        return i4Done;
    }

    i4Done = pi4CPSA_Inst_CPSMode_Ctrl(
        pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId), CPSA_CPS_MODE_SACD, 1);
    if (i4Done < 0)
        printk("[%s]Ena i4CPSA_Inst_CPSMode_Ctrl Fail:%d\n", MODNAME, i4Done);

    return i4Done;
}

INT32 CPSA_SACDCmdDisable(UINT16 u2CompId)
{
    int i4Done;

    pvSacdDecryptEnable(0);

    i4Done = pi4CPSA_Inst_CPSMode_Ctrl(
        pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId), CPSA_CPS_MODE_SACD, 0);
    if (i4Done < 0)
        printk("[%s]Dis i4CPSA_Inst_CPSMode_Ctrl Fail:%d\n", MODNAME, i4Done);

    i4Done = pi4CPSA_Inst_Disconnect(CPSA_COMP_SOURCE, u2CompId,
                                     CPSA_COMP_SINK, u2CompId);
    if (i4Done < 0)
        printk("[%s]i4CPSA_Inst_Disconnect Fail:%d\n", MODNAME, i4Done);

    return i4Done;
}

INT32 CPSA_SACDCmdSetCtrl(UINT16 u2CompId)
{
    int i4Done;
    X_CPSA_SACCTRL_INFO_T t_ctl;

    t_ctl.fgEnable = 1;
    i4Done = pi4CPSA_Inst_SetSACDControl(
        pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId), &t_ctl);
    if (i4Done < 0) {
        printk("[%s]i4CPSA_Inst_SetSACDControl Fail:%d\n", MODNAME, i4Done);
        return i4Done;
    }

    i4Done = p_SACDCLI_TestPhy();
    if (i4Done != 0) {
        printk("[%s]_SACDCLI_TestPhy Fail:%d\n", MODNAME, i4Done);
        return i4Done;
    }

    printk("[%s]eSacdGetVersion:%d\n", MODNAME, peSacdGetVersion());
    pvSacdDecryptEnable(1);

    return i4Done;
}

INT32 CPSA_SACDCmdDecrypt(UINT16 u2CompId, void *pvSrcSa, void *pvDstSa,
                          UINT32 u4Len)
{
    int i4Done;

    i4Done = p_i4CPSA_Inst_Decrypt(
        (void *)pu4CPSA_Inst_GetInstHandleFromCompId(u2CompId),
        (UINT32)pvSrcSa, (UINT32)pvDstSa, u4Len);
    if (i4Done < 0)
        printk("[%s]_i4CPSA_Inst_Decrypt Fail:%d\n", MODNAME, i4Done);

    return i4Done;
}

UINT32 kallsyms_lookup_name_diag(char *uc_symbol)
{
    UINT32 ui4Done;

    ui4Done = kallsyms_lookup_name(uc_symbol);
    if (ui4Done)
        printk("[%s]Symbol \"%s\" address is 0x%08x\n", MODNAME, uc_symbol,
               ui4Done);
    else
        printk("[%s]Symbol \"%s\" not found in /proc/allsyms!!\n", MODNAME,
               uc_symbol);

    return ui4Done;
}

static int sacd_read_open(struct inode *n, struct file *f)
{
    return 0;
}

static int sacd_read_release(struct inode *n, struct file *f)
{
    return 0;
}

/*
 * cgc.pu1Buf is swapped for a kernel buffer by the read and decrypt
 * commands and freed on exit, so callers of the other commands must pass
 * a null buffer.
 */
static int sacd_read_ioctl(struct inode *n, struct file *f, unsigned int cmd,
                           unsigned long arg)
{
    IOCTL_SACD_COMMAND *pcgc_in = (IOCTL_SACD_COMMAND *)arg;
    IOCTL_SACD_COMMAND cgc;
    UINT8 *pbuffer, *u1Obuf;
    int err, i;

    if (_IOC_TYPE(cmd) != SACD_IOC_MAGIC)
        return -ENOTTY;

    x_memset(&cgc, 0, sizeof(cgc));

    if (copy_from_user(&cgc, pcgc_in, sizeof(cgc))) {
        printk("[%s](%s,%d) Failed to copy from user\n", MODNAME, __func__,
               __LINE__);
        err = -EFAULT;
        goto out;
    }

    switch (cmd) {
    case SACD_IOC_INIT:
        cgc.u4Result = CPSA_SACDCmdEnable(compid);
        break;

    case SACD_IOC_AUTH:
        cgc.u4Result = CPSA_SACDCmdSetCtrl(compid);
        break;

    case SACD_IOC_READ:
        pbuffer = cgc.pu1Buf;
        cgc.pu1Buf = kmalloc(cgc.u4Sectors * SACD_RAW_SECTOR_SIZE, GFP_KERNEL);
        if (!cgc.pu1Buf) {
            printk("[%s](%s,%d) Failed to kmalloc\n", MODNAME, __func__,
                   __LINE__);
            err = -ENOMEM;
            goto out;
        }
        cgc.u4Result = p_IDECLI_OddRead(cgc.u4Offset, cgc.u4Sectors,
                                        cgc.pu1Buf,
                                        cgc.u4Sectors * SACD_RAW_SECTOR_SIZE,
                                        1);
        if (cgc.u4Result) {
            printk("[%s]LBA:0x%x %d Sectors Read Fail:%d\n", MODNAME,
                   cgc.u4Offset, cgc.u4Sectors, cgc.u4Result);
            break;
        }
        if (copy_to_user(pbuffer, cgc.pu1Buf,
                         cgc.u4Sectors * SACD_RAW_SECTOR_SIZE)) {
            printk("[%s](%s,%d) Failed to copy to user\n", MODNAME, __func__,
                   __LINE__);
            err = -EFAULT;
            goto out;
        }
        break;

    case SACD_IOC_DECRYPT:
        pbuffer = cgc.pu1Buf;
        cgc.pu1Buf = kmalloc(cgc.u4Sectors * SACD_RAW_SECTOR_SIZE, GFP_KERNEL);
        if (!cgc.pu1Buf) {
            printk("[%s](%s,%d) Failed to kmalloc\n", MODNAME, __func__,
                   __LINE__);
            err = -ENOMEM;
            goto out;
        }
        if (copy_from_user(cgc.pu1Buf, pbuffer,
                           cgc.u4Sectors * SACD_RAW_SECTOR_SIZE)) {
            printk("[%s](%s,%d) Failed to copy from user\n", MODNAME, __func__,
                   __LINE__);
            err = -EFAULT;
            goto out;
        }
        u1Obuf = kmalloc(SACD_RAW_SECTOR_SIZE, GFP_KERNEL);
        if (!u1Obuf) {
            printk("[%s](%s,%d) Failed to kmalloc\n", MODNAME, __func__,
                   __LINE__);
            err = -ENOMEM;
            goto out;
        }
        for (i = 0; i < cgc.u4Sectors; i++) {
            cgc.u4Result = CPSA_SACDCmdDecrypt(
                compid, cgc.pu1Buf + i * SACD_RAW_SECTOR_SIZE, u1Obuf,
                SACD_RAW_SECTOR_SIZE);
            memcpy(cgc.pu1Buf + i * SACD_SECTOR_SIZE,
                   u1Obuf + SACD_SECTOR_HEADER, SACD_SECTOR_SIZE);
        }
        kfree(u1Obuf);
        if (copy_to_user(pbuffer, cgc.pu1Buf,
                         cgc.u4Sectors * SACD_SECTOR_SIZE)) {
            printk("[%s](%s,%d) Failed to copy to user\n", MODNAME, __func__,
                   __LINE__);
            err = -EFAULT;
            goto out;
        }
        break;

    case SACD_IOC_UNINIT:
        cgc.u4Result = CPSA_SACDCmdDisable(compid);
        break;

    case SACD_IOC_DISC: {
        UINT32 u4SenseKey;

        cgc.u4Result = p_IDECLI_OddTestUnitReadyLoop(ODD_READY_TIMEOUT,
                                                     &u4SenseKey);
        if (cgc.u4Result)
            cgc.u4Result = u4SenseKey;
        break;
    }

    case SACD_IOC_SACD: {
        UINT32 u4Profile;

        cgc.u4Result = p_IDECLI_OddGetProfile(&u4Profile);
        if (cgc.u4Result == 0 && u4Profile != ODD_PROFILE_DVD_ROM)
            cgc.u4Result = -1;
        break;
    }

    default:
        return -ENOTTY;
    }

    err = 0;
    if (copy_to_user(pcgc_in, &cgc, sizeof(cgc))) {
        printk("[%s](%s,%d) Failed to copy to user\n", MODNAME, __func__,
               __LINE__);
        err = -EFAULT;
    }

out:
    if (cgc.pu1Buf)
        kfree(cgc.pu1Buf);

    return err;
}

static int __init sacd_read_init(void)
{
    int i4Done;

    if (minor)
        sacd_read_dev.minor = minor;

    printk("[%s] ========================================\n", MODNAME);
    printk("[%s] minor = %d\n", MODNAME, sacd_read_dev.minor);
    printk("[%s] compid = %d\n", MODNAME, compid);
    printk("[%s] ========================================\n", MODNAME);

    pi4CPSA_Inst_CPSMode_Ctrl =
        (void *)kallsyms_lookup_name_diag("i4CPSA_Inst_CPSMode_Ctrl");
    p_IDECLI_OddRead = (void *)kallsyms_lookup_name_diag("_IDECLI_OddRead");
    p_i4CPSA_Inst_Decrypt =
        (void *)kallsyms_lookup_name_diag("_i4CPSA_Inst_Decrypt");
    pi4CPSA_Inst_SetSACDControl =
        (void *)kallsyms_lookup_name_diag("i4CPSA_Inst_SetSACDControl");
    pu4CPSA_Inst_GetInstHandleFromCompId = (void *)kallsyms_lookup_name_diag(
        "u4CPSA_Inst_GetInstHandleFromCompId");
    pi4CPSA_Inst_Connect =
        (void *)kallsyms_lookup_name_diag("i4CPSA_Inst_Connect");
    pi4CPSA_Inst_Disconnect =
        (void *)kallsyms_lookup_name_diag("i4CPSA_Inst_Disconnect");
    pvSacdDecryptEnable =
        (void *)kallsyms_lookup_name_diag("vSacdDecryptEnable");
    p_SACDCLI_TestPhy = (void *)kallsyms_lookup_name_diag("_SACDCLI_TestPhy");
    peSacdGetVersion = (void *)kallsyms_lookup_name_diag("eSacdGetVersion");
    p_SACDCLI_FindTag = (void *)kallsyms_lookup_name_diag("_SACDCLI_FindTag");
    p_IDECLI_OddTestUnitReadyLoop =
        (void *)kallsyms_lookup_name_diag("_IDECLI_OddTestUnitReadyLoop");
    p_IDECLI_OddGetProfile =
        (void *)kallsyms_lookup_name_diag("_IDECLI_OddGetProfile");
    ppdisable_print =
        (void *)kallsyms_lookup_name_diag("__ksymtab_disable_print");

    if (!pi4CPSA_Inst_CPSMode_Ctrl || !p_IDECLI_OddRead ||
        !p_i4CPSA_Inst_Decrypt || !pi4CPSA_Inst_SetSACDControl ||
        !pu4CPSA_Inst_GetInstHandleFromCompId || !pi4CPSA_Inst_Connect ||
        !pi4CPSA_Inst_Disconnect || !pvSacdDecryptEnable ||
        !p_SACDCLI_TestPhy || !peSacdGetVersion ||
        !p_IDECLI_OddTestUnitReadyLoop || !p_IDECLI_OddGetProfile ||
        !p_SACDCLI_FindTag)
        return -EFAULT;

    if (pu4CPSA_Inst_GetInstHandleFromCompId(compid) != (UINT32)-1) {
        printk("[%s] compid = %d is used. Try another.\n", MODNAME, compid);
        return -EBUSY;
    }

    /* The firmware silences printk through this flag. */
    if (ppdisable_print)
        **ppdisable_print = 0;

    i4Done = misc_register(&sacd_read_dev);
    if (i4Done)
        printk(KERN_ERR "[%s]Unable to register misc device\n", MODNAME);

    return i4Done;
}

static void __exit sacd_read_exit(void)
{
    misc_deregister(&sacd_read_dev);
}

module_init(sacd_read_init);
module_exit(sacd_read_exit);
