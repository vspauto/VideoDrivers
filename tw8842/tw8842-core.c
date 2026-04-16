/*
 * Driver for Renesas TW8842 Video receiver
 *
 * Copyright (C) 2018-2022 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 *
 * Authors:
 *  Brian Kang <brian.kang.ry@renesas.com>
 *
 * Reference: tw8842
 *
 * Change History
 * ==============
 * 180327 0.0 BrianKang First comes from TW8846
 * 180410 0.1 BrianKang Add s_mbus_config,g_mbus_config. 
 * 180516 0.2 BrianKang Change DTV registers
 * 181105 0.3 BrianKang add MIPIRX,DTVB,LVDSRX1,LVDSRX2
 *  add R00A[3],R00A[1:0] on s_routing.
 *  add R040[3:0] on s_routing.
 *  report [dv.query:no-link] if subdev has no signal. I saw DTVA report DTVB's result.
 *  use R01E[0..6] instead of tw8842_dtv_has_signal. R01E[] is more faster.
 *  test LVDSRX1
 *  implement TestPattern on DTVA and DTVB
 *  support YUV MIPI output on LVDSRX1 and LVDSRX2 these have RGB24 input.
 *  DTVA start working(VP and MIPITX has same color issue. I assume interface was bad).
 * 181113 use media_bus_fmt
 *
 * 181115
 *  R65B[7]=0 LVDSRX2 PD makes incorrect DTVB clock signal, move to s_routing.
 * 181116
 *  DTVA RGB24 is working
 * 181119
 *  add MIPIRX register
 *
 * 191014 Upgrade to Yocto 3.21.0
 *  Prepare All-in-one version
 *  Need the format on port0.
 *  for example media-ctl -V "'tw8842 4-0044 dtvb':0 [UYVY8_1X16/1280x720]"
 *
 * 200121 Use I2C Master for TW8842
 *  Use SMBus for SIL9136
 *  Add YUV16 on SIL9135. Need to connect J20 & J21.
 *  BugFix LP11 check on rcar-csi2.
 *  GStreamr use
 *      gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink
 *      gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink
 *
 * 200218 Add 576P (UYYV 1/2/4 and RGB 1/2/3/4) on DTVB
 *        Implement MIPIRX and external TC358748 routines. 
 *
 * 200220 Remove DEOnly on LVDSRX1 & LVDSRX2.
 *          Use hCrop on LVDSRX1 & LVDSRX2.
 *          Adjust VBP hDE:4
 * 200221 Use the measured hStart & vStart on cropping.
 *        Use 2lane between TC3587 and MIPIRX on 720P_RGB_4 and 1080P_UYVY_4.
 * 200224 Support VirtualChannel
 *
 * 220923 For Yocto BSP 5.9.0
 *
 * TODO List
 * =========
 * test 720P30R routine.
 * Implement 720P30_37, 720P30_74, and 1080P30.
 * Implement 576P on mipirx.
 *
 * Errta List
 * =========
 * Errta #HW1
 *    Do not connect TW-Dongle. 2 I2C master make conflict.
 *    If you want to use TW-Dongle, Connect it when H3 does not use I2C.
 * Errta #HW2
 *    TC3587 need REFCLK that comes from SIL9136. 
 *    So, Download SIL9135 register first, and then check TC3587 ID.
 * Errta #HW3
 *    LVDSRX1 can not support 1080P_RGB_3 and 1080P_RGB_4.
 *    LVDSRX2 is working 
 *
 * Errta #SW1
 *    vspfilter on Yocto 3.21.0 is broken. Do not use vspfilter.
 * Errta #SW2
 *    GStreamer video is shaking on 720P & 1080P. Because it has the dropping frame.
 *    Use "systemctl stop weston" and, 
 *      "rcar-capture" or "rcar-capture -s 1920x1080"
 * Errta #SW3
 *    480I->576I generates Green Video on DTBV.
 * Errta #SW4
 *    4Lane between TC3587 and MIPIRX is broken on 720P_RGB_4 and 1080P_UYVY_4.     
 *    To validate MIPIRX and MIPITX interface, SW use 2Lane on.
 *    720P_UYVY_4 and 1080P_RGB_4 are working. 
 *
 * Errara #SW5
 *    GStreamer is broken. Can not use on Salvator-xs.
 */

#define DEBUG

#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_graph.h>
#include <linux/regmap.h>
#include <linux/slab.h>
#include <linux/v4l2-dv-timings.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-dv-timings.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-fwnode.h>
#include "tw8842.h"
#include "tw8842_reg.h"
#include "tw8842_dc_a_reg.h"

#define    bk_pr_err(fmt,args...) pr_err(fmt,##args)
#define    bk_pr_debug(fmt,args...) pr_debug(fmt,##args)
#define    bk_pr_warning(fmt,args...) pr_debug(fmt,##args)


/*-------------------------------------------------------------------
 * global utilities
 */
 
/**
 * convert fi to the internal format 
 *    1001/30000 = 29.97002997 => 100/2997 
 *    1001/60000 = 59.94005994 => 100/5994
 *  1/60                     => 100/6000
 */
static void tw8842_convert_interval_100(
    struct v4l2_subdev_frame_interval *fi, 
    u32 *numerator, u32 *denominator)
{
    u64 temp64;

    temp64 = fi->interval.denominator;
    temp64 *= 100; /**< max 60000*100=0x5B8D80 */
    temp64 /= fi->interval.numerator;
    *denominator = (u32)temp64;
    *numerator = 100;
}
void tw8842_convert_fps_to_internal100(
    struct v4l2_subdev_frame_interval *dest_fi, 
    struct v4l2_subdev_frame_interval *src_fi)
{
    u64 temp64;

    temp64 = src_fi->interval.denominator;
    temp64 *= 100; /**< max 60000*100=0x5B8D80 */
    temp64 /= src_fi->interval.numerator;
    dest_fi->interval.numerator = 100;
    dest_fi->interval.denominator = (u32)temp64;
}

void tw8842_convert_fps_from_internal100(
    struct v4l2_subdev_frame_interval *dest_fi, 
    struct v4l2_subdev_frame_interval *src_fi)
{
    u64 temp64;

    temp64 = src_fi->interval.denominator;
    temp64 /= 100;
    temp64 *= 100;
    if((u32)temp64 == src_fi->interval.denominator) {
        dest_fi->interval.numerator = 1;
        dest_fi->interval.denominator = src_fi->interval.denominator / 100;
    }
    else {
        dest_fi->interval.numerator = src_fi->interval.numerator;
        dest_fi->interval.denominator = src_fi->interval.denominator;
    }
}

/**
 * convert v4l2_mbus_framefmt->code to pixelformat
 */
u32 tw8842_convert_media_bus_fmt_to_pixelformat(u32 media_bus_fmt)
{
    if(media_bus_fmt == MEDIA_BUS_FMT_RGB888_1X24)
        return V4L2_PIX_FMT_BGR24;
    /* MEDIA_BUS_FMT_UYVY8_1X16 or MEDIA_BUS_FMT_UYVY8_2X8 */        
    return V4L2_PIX_FMT_UYVY;                
}

/**
 * convert v4l2_mbus_framefmt->code to string
 * need char string[20];
 */
void tw8842_convert_code_to_str(u32 media_bus_code, char *str)
{
    switch(media_bus_code) {
    case MEDIA_BUS_FMT_RGB888_1X24:
        strcpy(str,"RGB888_1X24");
        break;
    case MEDIA_BUS_FMT_UYVY8_2X8: 
        strcpy(str,"UYVY8_2X8");
        break;
    case MEDIA_BUS_FMT_UYVY8_1X16:
        strcpy(str,"UYVY8_1X16");
        break;
    default:
        sprintf(str, "Unknown [%04x]",media_bus_code);
        break;
    }
}
/**
 * convert v4l2_mbus_framefmt->field to string
 * need char string[20];
 *
 * 0:V4L2_FIELD_ANY
 * 1:V4L2_FIELD_NONE
 * 4:V4L2_FIELD_INTERLACED
 * 7:V4L2_FIELD_ALTERNATE
 * 8:V4L2_FIELD_INTERLACED_TB
 * 9:V4L2_FIELD_INTERLACED_BT
 */
void tw8842_convert_field_to_str(u32 field, char *str)
{    
    switch(field) {
    case V4L2_FIELD_ANY:
        strcpy(str,"ANY:0");
        break;
    case V4L2_FIELD_NONE:
        strcpy(str,"NONE:1");
        break;
    case V4L2_FIELD_INTERLACED:
        strcpy(str,"INTERLACED:4");
        break;
    case V4L2_FIELD_ALTERNATE:
        strcpy(str,"ALTERNATE:7");
        break;
    case V4L2_FIELD_INTERLACED_TB:
        strcpy(str,"INTERLACED_TB:8");
        break;
    case V4L2_FIELD_INTERLACED_BT:
        strcpy(str,"INTERLACED_BT:9");
        break;
    default:
        sprintf(str,"Unknown [%d]",field);
        break;
    }
}

/**
 * convert v4l2_mbus_framefmt->field to string
 * need char string[12];
 */
void tw8842_convert_input_to_str(int input, char *str)
{
    switch(input) {
    case TW8842_CSI2_AFE_SINK:      strcpy(str,"afe"); break;
    case TW8842_CSI2_MIPIRX_SINK:   strcpy(str,"mipirx"); break;
    case TW8842_CSI2_DTVA_SINK:     strcpy(str,"dtva"); break;
    case TW8842_CSI2_DTVB_SINK:     strcpy(str,"dtvb"); break;
    case TW8842_CSI2_LVDSRX1_SINK:  strcpy(str,"lvdsrx1"); break;
    case TW8842_CSI2_LVDSRX2_SINK:  strcpy(str,"lvdsrx2"); break;
    default:
        sprintf(str,"Unknown [%d]",input);
        break;
    }
}

/**
 * convert pixelformat to string
 * need char string[10];
 * or use %c%c%c with 
 */
void tw8842_convert_pixelformat_to_str(u32 pixelformat, char *str)
{
    sprintf(str, "%c%c%c%c",
        pixelformat & 0xFF,
       (pixelformat >> 8) & 0xff,
       (pixelformat >> 16) & 0xff,
       (pixelformat >> 24) & 0xff);       
}

/**
 * print mbus format.
 * driver support UYVY8_1X16.
 */
void tw8842_pr_mbus_framefmt(
    const char *func, 
    struct tw8842_state *state,
    struct v4l2_mbus_framefmt *mbusformat)
{
    char strings[200];
    char temp[50];

    strcpy(strings, func);
    sprintf(strings,"%s %dx%d ",func,mbusformat->width, mbusformat->height);

    tw8842_convert_field_to_str(mbusformat->field, temp);
    strcat(strings, temp);
    strcat(strings, " ");

    tw8842_convert_code_to_str(mbusformat->code, temp);
    strcat(strings, temp);
    strcat(strings, " ");
    
    strcat(strings, " + ");
    sprintf(temp, "tx input_pad:%d %dLane @%d/%d",
        state->tx.input,
        state->tx.lane, 
        state->tx.fi.interval.numerator,
        state->tx.fi.interval.denominator);
    strcat(strings, temp);
    strcat(strings, "\n");

    bk_pr_debug("%s",strings);
}

/**
 * print format timing fi for DTV.
 * Do not use for AFE.
 */
void tw8842_print_dtv_info(const char *func, 
    struct tw8842_state *state,
    struct v4l2_mbus_framefmt *format, 
    struct v4l2_dv_timings *timings,
    struct v4l2_subdev_frame_interval *fi)
{
    struct v4l2_bt_timings *bt = &timings->bt;
    char s_Code[20];
    char s_Input[12];

    tw8842_convert_input_to_str(state->tx.input, s_Input);
    tw8842_convert_code_to_str(format->code, s_Code);
        
    bk_pr_debug("%s %s %dlane, %dx%d%s %s, %dx%d%s@%lldHz, @%d/%d\n",
        func,s_Input,
        state->tx.lane,
        format->width,format->height,
        format->field==1 ? "P":"I",
        s_Code,
        bt->width,bt->height,bt->interlaced ? "I":"P", bt->pixelclock,
        fi->interval.numerator, fi->interval.denominator);
}

/**
 * print format.
 * 
 */
void tw8842_print_format(const char *func,  struct v4l2_mbus_framefmt *format)
{
    char s_Code[20];
    
    tw8842_convert_code_to_str(format->code,s_Code);
    bk_pr_debug("%s %dx%d%s %s\n",
        func,
        format->width, format->height,
        format->field ==1 ? "P":"I",
        s_Code);
}

/**
 * fill format from timings
 */
void tw8842_fill_format(struct v4l2_mbus_framefmt *format, struct v4l2_dv_timings *timings)
{
    format->width = timings->bt.width;
    format->height = timings->bt.height;
    format->field = timings->bt.interlaced ? V4L2_FIELD_INTERLACED : V4L2_FIELD_NONE; 
                                        /* or V4L2_FIELD_ALTERNATE */
}
/**
 * fill timings from format & fps
 */
int tw8842_fill_timings(struct v4l2_dv_timings *timings, 
    struct v4l2_mbus_framefmt *format, 
    struct v4l2_subdev_frame_interval *fi)
{
    struct v4l2_bt_timings *bt = &timings->bt;

    timings->type = V4L2_DV_BT_656_1120;
    
    bt->width = format->width;
    bt->height = format->height;
    bt->interlaced = format->field == V4L2_FIELD_NONE ? 0:1;
    
    //@see tw8842_measure_read_lvds()
    //@see tw8842_dtv_fill_dv_timings()
    return 0;
}    
    





/*-------------------------------------------------------------------
 * I2C
 */
/* read/write */
int WriteTW8842(struct i2c_client *i2c_client, u8 reg, u8 val)
{
    s32 ret;
    unsigned char data[2] = { reg & 0xff, val };

    ret = i2c_master_send(i2c_client, data, 2);
    if (ret < 2) {
        dev_err(&i2c_client->dev, "%s: i2c write error, reg:0x%x ret:%d\n",
             __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    return 0;
}

int WriteTW8842S(struct i2c_client *i2c_client, struct reg_value *config, int size)
{
    int i;
    int ret;

    if(i2c_client ==NULL)
        return 1;
        
    for(i=0; i < size; i++) {
        ret = WriteTW8842(i2c_client, config[i].reg, config[i].value);
        if(ret)
            return ret;
    }
    return 0;
}
int WriteTW8842_smbus(struct i2c_client *i2c_client, u8 reg, u8 val)
{
    s32 ret;

    ret = i2c_smbus_write_byte_data(i2c_client, reg, val);
    if (ret < 0) {
        dev_info(&i2c_client->dev,
            "%s(0x%02X,0x%02X) error\n", __func__,
            reg, val);
        return -1;
    }
    return 0;
}
int WriteTW8842S_smbus(struct i2c_client *i2c_client, struct reg_value *config, int size)
{
    int i;
    int ret;

    if(i2c_client ==NULL)
        return 1;

    for(i=0; i < size; i++) {
        ret = WriteTW8842_smbus(i2c_client, config[i].reg, config[i].value);
        if(ret)
            return ret;
    }
    return 0;
}
int WriteTW8842_22(struct i2c_client *i2c_client, u16 reg, u16 val)
{
    unsigned char data[4];
    int ret;
    
    data[0] = (reg >> 8);
    data[1] = (reg & 0xFF);    
    data[2] = (val >> 8);
    data[3] = (val & 0xFF);        
    ret = i2c_master_send(i2c_client, data, 4);
    if (ret < 4) {
        dev_err(&i2c_client->dev, "%s: i2c send addr error, reg:0x%x ret:%d\n",    
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    return 0;
}
int WriteTW8842_24(struct i2c_client *i2c_client, u16 reg, u32 val)
{
    unsigned char data[6];
    int ret;
    
    data[0] = (reg >> 8);
    data[1] = (reg & 0xFF);    
    data[2] = (val >> 24) & 0xFF;
    data[3] = (val >> 16) & 0xFF;        
    data[4] = (val >> 8)  & 0xFF;
    data[5] = (val & 0xFF);        
    ret = i2c_master_send(i2c_client, data, 6);
    if (ret < 6) {
        dev_err(&i2c_client->dev, "%s: i2c send addr error, reg:0x%x ret:%d\n",    
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    return 0;
}
int WriteTW8842S_Multi(struct i2c_client *i2c_client, struct reg_multi_value *config, int size)
{
    int i;
    int ret=0;

    if(i2c_client==NULL)
        return 1;

    for(i=0; i < size; i++) {
        if(config[i].type[0] == 'W') {
            if(config[i].type[2] == '4')
                ret = WriteTW8842_24(i2c_client, config[i].reg, config[i].value);
            else if(config[i].type[2] == '2')
                ret = WriteTW8842_22(i2c_client, config[i].reg, (u16)config[i].value);
            else                
                ret = WriteTW8842(i2c_client, (u8)config[i].reg, (u8)config[i].value);                
        }
        else {
            bk_pr_err("Err %s Unknown Command [%s]\n",__func__,config[i].type);
            ret = 1;
        }
        if(ret)
            return ret;
    }
    return 0;
}


int ReadTW8842(struct i2c_client *i2c_client, u8 reg, u8 *val)
{
    int ret;
    unsigned char data[1] = { reg & 0xff };

    ret = i2c_master_send(i2c_client, data, 1);
    if (ret < 1) {
        dev_err(&i2c_client->dev, "%s: i2c send error, reg:0x%x ret:%d\n",    
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    ret = i2c_master_recv(i2c_client, val, 1);
    if (ret < 1) {
        dev_err(&i2c_client->dev, "%s: i2c recv error, reg:0x%x ret:%d\n",
             __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }

    return 0;
}
int ReadTW8842WordInc(struct i2c_client *i2c_client, u8 reg, u16 *val)
{
    int ret;
    unsigned char data[2] = { reg & 0xff };

    ret = i2c_master_send(i2c_client, data, 1);
    if (ret < 1) {
        dev_err(&i2c_client->dev, "%s: i2c send error, reg:0x%x ret:%d\n",    
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    ret = i2c_master_recv(i2c_client, data, 2);
    if (ret < 2) {
        dev_err(&i2c_client->dev, "%s: i2c recv error, reg:0x%x ret:%d\n", 
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    *val = data[0];
    *val <<=8;
    *val |= data[1];
    return 0;
}
int ReadTW8842_smbus(struct i2c_client *i2c_client, u8 reg, u8 *val)
{
    int ret;

    ret = i2c_smbus_read_byte_data(i2c_client, reg);
    if (ret < 0) {
        dev_info(&i2c_client->dev,
            "%s(0x%02X) error\n", __func__, reg);
        return ret;
    }
    *val = (u8)ret;
    return 0;
}

/*
     BigEndian     0xABCD     0xAB 0xCD
 LittleEndian    0xABCD    0xCD 0xAB
*/
int ReadTW8842WordInc_LE_smbus(struct i2c_client *i2c_client, u8 reg, u16 *val)
{
    int ret0,ret1;

    ret0 = i2c_smbus_read_byte_data(i2c_client, reg);
    if (ret0 < 0) {
        dev_info(&i2c_client->dev,
            "%s(0x%02X) error\n", __func__, reg);
        return ret0;
    }
    ret1 = i2c_smbus_read_byte_data(i2c_client, reg+1);
    if (ret1 < 0) {
        dev_info(&i2c_client->dev,
            "%s(0x%02X) error\n", __func__, reg+1);
        return ret1;
    }
    *val = (u8)ret1;
    *val <<= 8;
    *val |= (u8)ret0;

    return 0;
}

int ReadTW8842_22(struct i2c_client *i2c_client, u16 reg, u16 *val)
{
    unsigned char data[2];
    int ret;
    data[0] = (reg >> 8);
    data[1] = (reg & 0xFF);
    
    ret = i2c_master_send(i2c_client, data, 2);
    if (ret < 2) {
        dev_err(&i2c_client->dev, "%s: i2c send error, reg:0x%x ret:%d\n",    
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    ret = i2c_master_recv(i2c_client, data, 2);
    if (ret < 2) {
        dev_err(&i2c_client->dev, "%s: i2c recv error, reg:0x%x ret:%d\n",
             __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    *val = data[0];
    *val <<= 8;
    *val |= data[1];

    return 0;
}
int ReadTW8842_24(struct i2c_client *i2c_client, u16 reg, u32 *val)
{
    unsigned char data[4];
    int ret;
    data[0] = (reg >> 8);
    data[1] = (reg & 0xFF);
    
    ret = i2c_master_send(i2c_client, data, 2);
    if (ret < 2) {
        dev_err(&i2c_client->dev, "%s: i2c send error, reg:0x%x ret:%d\n",    
            __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    ret = i2c_master_recv(i2c_client, data, 4);
    if (ret < 4) {
        dev_err(&i2c_client->dev, "%s: i2c recv error, reg:0x%x ret:%d\n",
             __func__, reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    *val  = data[0];    *val <<= 8;
    *val |= data[1];    *val <<= 8;
    *val |= data[2];    *val <<= 8;
    *val |= data[3];

    return 0;
}




/** -----------------------------------  
 *    SIL9135
 *  -----------------------------------
 */


static struct reg_value DTV_SIL9135_Packet[]={
    {0x18,0x54},{0x13,0x0f},{0x14,0x20},{0x15,0x00},
    {0x16,0x00},{0x26,0x60},{0x37,0x03},{0x37,0x00}
};
/**
 * Initialize SIL9135
 *
 * is_dc_b
 *  DAUGHTER_CARD_A
 *  DAUGHTER_CARD_B
 * mode
 *   0:SIL9135_MODE_RGB24
 *   1:SIL9135_MODE_YUV24
 *   2:SIL9135_MODE_CVBS
 *   3:SIL9135_MODE_YUV16
 */
/*
    DC_A SIL9135 I2C_ID 0x60,0x68
            RGB24   YUV24   CVBS    YUV16  TW8842 DTV.
    -----   -----   -----   -----   -----
    R4A     0x90    0x90    0x9A    0x9A
    R56     0x00    0x02    0x02   (0x04)=>R052[2:0]=001b
    R5F     0x00    0x08    0xC0    0xC0      

    DC_B SIL9135 I2C_ID 0x62,0x6A
            RGB24   YUV24   CVBS    YUV16
    -----   -----   -----   -----   ----- 
    R4A     0x90    0x90    0x9A    0x9A
    R56     0x00    0x02    0x02   (0x00)=>R0B2[2:0]=000b
    R5F     0x00    0x08    0xC0    0xC0      
*/
int tw8842_init_sil9135(struct tw8842_state *state, 
    int is_dc_b, 
    int mode)
{
    struct i2c_client *dc_client;
    u8 bTemp0,bTemp1;

    if(state->is_dummy) {
        return 0;
    }

    if(is_dc_b == DAUGHTER_CARD_B)
        dc_client = state->dc_b;
    else
        dc_client = state->dc_a;

    if(dc_client == NULL) {
        bk_pr_debug("Err %s dc_%s==NULL\n",__func__, is_dc_b ? "b":"a");
        return 0;
    }    

    //BKFYI, below two registers are used on DTVB_SIL9135_YUV16_VIDEO[].
    //WriteTW8842_smbus(dc_client, 0xB9,0xFF); used on    
    //WriteTW8842_smbus(dc_client, 0xBA,0xFF); used on DTVB_SIL9135_YUV16_VIDEO[]
        
    WriteTW8842_smbus(dc_client, 0x09,0x11);    
        //SYS_SWTCHC. [4] 1=Enable DDC port #0, [0] 1=Enable TMDS port #0
    WriteTW8842_smbus(dc_client, 0x05,0xd0);
        //[7]Automatic HDCP reset. 0 = Normal operation
        //[6]Automatic Audio Clock Regeneration (ACR) reset.
        //[4]Automatic software reset
        //[0] 1=Manual software reset.
    WriteTW8842_smbus(dc_client, 0x08,0x06);
        //[2] 1=24bit mode. [1] 1=Invert the output clock.
    //WriteTW8842_smbus(dc_client,0x79,0x06);    //default
    WriteTW8842_smbus(dc_client, 0x88,0x88);
        //This bit should be written to 0x88 after each hardware reset.
    WriteTW8842_smbus(dc_client, 0x89,0x16);    
        //This bit should be written to 0x16 after each hardware reset.
    WriteTW8842_smbus(dc_client, 0x81,0x00);    
        //default:0x20. [5] 0=Disable. 
        // set this bit to 0 for proper operation with longer cables and/or weak source devices.
    WriteTW8842_smbus(dc_client, 0xb6,0xc1);    //AEC_EN1
    WriteTW8842_smbus(dc_client, 0xb7,0x86);    //AEC_EN2
    WriteTW8842_smbus(dc_client, 0xb8,0x01);    //AEC_EN3
    //WriteTW8842_smbus(dc_client, 0x5f,0xC0);    //....remove
    switch(mode) {
    case SIL9135_MODE_RGB24:    bTemp0 = 0x90; break;
    case SIL9135_MODE_YUV24:    bTemp0 = 0x90; break;
    case SIL9135_MODE_CVBS:     bTemp0 = 0x9A; break;
    default: /*YUV16*/          bTemp0 = 0x9A; break; 
    }    
    WriteTW8842_smbus(dc_client, 0x4a,bTemp0);
    WriteTW8842_smbus(dc_client, 0x48,0x00); 
        //  SIL9135 R48[6] Invert hPol R48[7] Invert vPol
        //  we can read Input Pol at
        //        SIL9135 R55[0] Input  hPol R55[1] Input vPol
    WriteTW8842_smbus(dc_client, 0x49,0x01);    
        //[0]  Enable range clip 0-255 to 16-235 (RGB and Y) 
        //                   and 0-255 to 16-240 (CbCr):  
    WriteTW8842_smbus(dc_client, 0x08,0x07);    
        //Remove PowerDown [0] 1=Normal
    WriteTW8842_smbus(dc_client, 0xb5,0x0C);    
        //RB5[3]:Reserved RB5[2]:AVC_EN. Use R5F[].
    if(is_dc_b == DAUGHTER_CARD_B) {
        switch(mode) {
        case SIL9135_MODE_RGB24:    bTemp0 = 0x00; bTemp1 = 0x00; break;
        case SIL9135_MODE_YUV24:    bTemp0 = 0x02; bTemp1 = 0x08; break;
        case SIL9135_MODE_CVBS:     bTemp0 = 0x02; bTemp1 = 0xC0; break;
        default: /*YUV16*/          bTemp0 = 0x00; bTemp1 = 0xC0; break; 
        }      
    }
    else {        
        switch(mode) {
        case SIL9135_MODE_RGB24:    bTemp0 = 0x00; bTemp1 = 0x00; break;
        case SIL9135_MODE_YUV24:    bTemp0 = 0x02; bTemp1 = 0x08; break;
        case SIL9135_MODE_CVBS:     bTemp0 = 0x02; bTemp1 = 0xC0; break;
        default: /*YUV16*/          bTemp0 = 0x04; bTemp1 = 0xC0; break; /*Note1*/
        }
        /*Note1. To support TC3587, SIL9135 use R56=0x04 (mapping).
                 DTVA needs R052=0x01 */      
    }  
    WriteTW8842_smbus(dc_client, 0x56,bTemp0);    
        //Video channel mapping. see upper summary
    WriteTW8842_smbus(dc_client, 0x5F,bTemp1);    
        //the auto video output format for AVC mode: see upper summary


    if(is_dc_b == DAUGHTER_CARD_B)
        dc_client = state->dc_b_packet;
    else
        dc_client = state->dc_a_packet;
    if(dc_client == NULL) {
        bk_pr_debug("Err %s dc_%s==NULL\n",__func__, is_dc_b ? "b_packet":"a_packet");
        return 0;
    }  
    WriteTW8842S_smbus(state->dc_a_packet, 
        DTV_SIL9135_Packet,
        ARRAY_SIZE(DTV_SIL9135_Packet));

    return 0;      
}

/** -----------------------------------  
 *    TC3587
 *  -----------------------------------
 */


/**
 * update TC3587 registers
 *
 * input
 *  sdformat->format.width,sdformat->format.height
 *  sdformat->format.field
 *  sdformat->format.code
 *  state->tx.lane
 *
 * related tables 
 *  DTVA_TC3587_CVBS_480I[]
 *  DTVA_TC3587_CVBS_576I[]
 *  DTVA_TC3587_480P_24TO_1Lane[]
 *  DTVA_TC3587_480P_24TO_2Lane[]
 *  DTVA_TC3587_480P_24TO_3Lane[]
 *  DTVA_TC3587_480P_16TO_1Lane[]
 *  DTVA_TC3587_480P_16TO_2Lane[]
 *  DTVA_TC3587_720P60_24TO_2Lane[]
 *  DTVA_TC3587_720P60_24TO_3Lane[]
 *  DTVA_TC3587_720P60_24TO_4Lane[]
 *  DTVA_TC3587_720P60_16TO_2Lane[]
 *  DTVA_TC3587_720P60_16TO_4Lane[]
 *  DTVA_TC3587_1080P60_24TO_2Lane[]
 *  DTVA_TC3587_1080P60_24TO_3Lane[]
 *  DTVA_TC3587_1080P60_24TO_4Lane[]
 *  DTVA_TC3587_1080P60_16TO_1Lane[]
 *  DTVA_TC3587_1080P60_16TO_2Lane[]
 *  DTVA_TC3587_1080P60_16TO_4Lane[]
 *  DTVA_TC3587_720P30_24TO_1Lane[]
 *  DTVA_TC3587_720P30_24TO_2Lane[]
 *  DTVA_TC3587_720P30_24TO_3Lane[]
 *  DTVA_TC3587_720P30_16TO_1Lane[]
 *  DTVA_TC3587_720P30_16TO_2Lane[]
 *  DTVA_TC3587_720P30_16TO_4Lane[]
 *  DTVA_TC3587_1080P30_24TO_2Lane[]
 *  DTVA_TC3587_1080P30_24TO_3Lane[]
 *  DTVA_TC3587_1080P30_24TO_4Lane[]
 *  DTVA_TC3587_1080P30_16TO_1Lane[]
 *  DTVA_TC3587_1080P30_16TO_2Lane[]
 *  DTVA_TC3587_1080P30_16TO_4Lane[]
 */   
int tw8842_setup_tc3587_regs(struct tw8842_state *state, struct v4l2_subdev_format *sdformat)
{
    struct reg_multi_value *p_table=NULL;
    int size=0;
    char debug_str[32];
#if 1 //Errta #SW3
    unsigned int tx_lane;


    if(state->tx.lane==4 
    && sdformat->format.width == 1920
    && sdformat->format.height == 1080
    && (sdformat->format.code == MEDIA_BUS_FMT_UYVY8_2X8
     || sdformat->format.code == MEDIA_BUS_FMT_UYVY8_1X16)
    ) {
        tx_lane = 2;
    }
    if(state->tx.lane==4 
    && sdformat->format.width == 1280
    && sdformat->format.height == 720
    && sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) {
        tx_lane = 2;
    }
    else {
        tx_lane = state->tx.lane;
    }
#endif
    
    if(state->is_dummy) {
        return 0;
    }            
    strcpy(debug_str,"Something Wrong!");

    if(sdformat->format.width==720 && sdformat->format.field == V4L2_FIELD_INTERLACED) {        
        if(sdformat->format.height == 576) {
            p_table = DTVA_TC3587_CVBS_576I;
            size = ARRAY_SIZE(DTVA_TC3587_CVBS_576I);
            strcpy(debug_str,"TC3587_CVBS_576I");
        }
        else {/* 480I */
            p_table = DTVA_TC3587_CVBS_480I;
            size = ARRAY_SIZE(DTVA_TC3587_CVBS_480I);
            strcpy(debug_str,"TC3587_CVBS_576I");
        }
    }                    
    else if(sdformat->format.width==720) {
        if(sdformat->format.height == 576) {
            /* 576P */
            bk_pr_err("Err %s No 576P table!\n",__func__);
            return 1;    
        }
        /* 480P */
        if(sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) {
            switch(state->tx.lane) {
            case 1:
                p_table = DTVA_TC3587_480P_24TO_1Lane;
                size = ARRAY_SIZE(DTVA_TC3587_480P_24TO_1Lane);
                strcpy(debug_str,"TC3587_480P_24TO_1Lane");
                break;
            case 2:
                p_table = DTVA_TC3587_480P_24TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_480P_24TO_2Lane);
                strcpy(debug_str,"TC3587_480P_24TO_2Lane");                    
                break;
            case 3:
                p_table = DTVA_TC3587_480P_24TO_3Lane;
                size = ARRAY_SIZE(DTVA_TC3587_480P_24TO_3Lane);
                strcpy(debug_str,"TC3587_480P_24TO_3Lane");
                break;
            default:
                bk_pr_err("Err %s %dx%d RGB %dLane\n",__func__,
                    sdformat->format.width, sdformat->format.height,
                    state->tx.lane);
                return 2;    
            }            
        }
        else { //..sdformat->format.code = MEDIA_BUS_FMT_UYVY8_1X16;
            switch(state->tx.lane) {
            case 1:
                p_table = DTVA_TC3587_480P_16TO_1Lane;
                size = ARRAY_SIZE(DTVA_TC3587_480P_16TO_1Lane);
                strcpy(debug_str,"TC3587_480P_16TO_1Lane");
                break;
            case 2:
                p_table = DTVA_TC3587_480P_16TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_480P_16TO_2Lane);
                strcpy(debug_str,"TC3587_480P_16TO_2Lane");
                break;
            default:
                bk_pr_err("Err %s %dx%d UYVY %dLane\n",__func__,
                    sdformat->format.width, sdformat->format.height,
                    state->tx.lane);
                return 3;    
            }            
        }
    }        
    else if(sdformat->format.width==1280 && sdformat->format.height ==720) {
        if(sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) {
#if 1 //Errta #SW3
            switch(tx_lane) {
#else
            switch(state->tx.lane) {
#endif
            case 2:
                p_table = DTVA_TC3587_720P60_24TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_720P60_24TO_2Lane);
                strcpy(debug_str,"TC3587_720P60_24TO_2Lane");
                break;
            case 3:
                p_table = DTVA_TC3587_720P60_24TO_3Lane;
                size = ARRAY_SIZE(DTVA_TC3587_720P60_24TO_3Lane);
                strcpy(debug_str,"TC3587_720P60_24TO_3Lane");
                break;
            case 4:
                p_table = DTVA_TC3587_720P60_24TO_4Lane;
                size = ARRAY_SIZE(DTVA_TC3587_720P60_24TO_4Lane);
                strcpy(debug_str,"TC3587_720P60_24TO_4Lane");
                break;
            default:
                bk_pr_err("Err %s %dx%d RGB %dLane\n",__func__,
                    sdformat->format.width, sdformat->format.height,
                    state->tx.lane);
                return 4;    
            }            
        }
        else { //..sdformat->format.code = MEDIA_BUS_FMT_UYVY8_1X16;
            switch(state->tx.lane) {
            case 1:
                p_table = DTVA_TC3587_720P60_16TO_1Lane;
                size = ARRAY_SIZE(DTVA_TC3587_720P60_16TO_1Lane);
                strcpy(debug_str,"TC3587_720P60_16TO_1Lane");
                break;
            case 2:
                p_table = DTVA_TC3587_720P60_16TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_720P60_16TO_2Lane);
                strcpy(debug_str,"TC3587_720P60_16TO_2Lane");
                break;
            case 4:
                p_table = DTVA_TC3587_720P60_16TO_4Lane;
                size = ARRAY_SIZE(DTVA_TC3587_720P60_16TO_4Lane);
                strcpy(debug_str,"TC3587_720P60_16TO_4Lane");
                break;
            default:
                bk_pr_err("Err %s %dx%d UYVY %dLane\n",__func__,
                    sdformat->format.width, sdformat->format.height,
                    state->tx.lane);
                return 5;    
            }            
        }
    }
    else if(sdformat->format.width==1920 && sdformat->format.height ==1080) {
        if(sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) { 
            switch(state->tx.lane) {
            case 2:
                p_table = DTVA_TC3587_1080P60_24TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_1080P60_24TO_2Lane);
                strcpy(debug_str,"TC3587_1080P60_24TO_2Lane");
                break;
            case 3:
                p_table = DTVA_TC3587_1080P60_24TO_3Lane;
                size = ARRAY_SIZE(DTVA_TC3587_1080P60_24TO_3Lane);
                strcpy(debug_str,"TC3587_1080P60_24TO_3Lane");
                break;
            case 4:
                p_table = DTVA_TC3587_1080P60_24TO_4Lane;
                size = ARRAY_SIZE(DTVA_TC3587_1080P60_24TO_4Lane);
                strcpy(debug_str,"TC3587_1080P60_24TO_4Lane");
                break;
            default:
                bk_pr_err("Err %s %dx%d RGB %dLane\n",__func__,
                    sdformat->format.width, sdformat->format.height,
                    state->tx.lane);
                return 6;    
            }            
        }
        else { //..sdformat->format.code = MEDIA_BUS_FMT_UYVY8_1X16;
#if 1 //Errta #SW3
            switch(tx_lane) {
#else
            switch(state->tx.lane) {
#endif
            case 1:
                p_table = DTVA_TC3587_1080P60_16TO_1Lane;
                size = ARRAY_SIZE(DTVA_TC3587_1080P60_16TO_1Lane);
                strcpy(debug_str,"TC3587_1080P60_16TO_1Lane");
                break;
            case 2:
                p_table = DTVA_TC3587_1080P60_16TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_1080P60_16TO_2Lane);
                strcpy(debug_str,"TC3587_1080P60_16TO_2Lane");
                break;
            case 4:
                p_table = DTVA_TC3587_1080P60_16TO_2Lane;
                size = ARRAY_SIZE(DTVA_TC3587_1080P60_16TO_2Lane);
                strcpy(debug_str,"TC3587_1080P60_16TO_2Lane");
                break;
            default:
                bk_pr_err("Err %s %dx%d UYVY %dLane\n",__func__,
                    sdformat->format.width, sdformat->format.height,
                    state->tx.lane);
                return 7;    
            }            
        }
    }
    else {
        bk_pr_err("Err %s %dx%d \n",__func__,
                    sdformat->format.width, sdformat->format.height);
        return 8;                        
    }        

    bk_pr_debug("%s download %s\n",__func__,debug_str); 
    if(size)
        WriteTW8842S_Multi(state->dc_a_tc, p_table, size);     
    
    return 0;
}

/** -----------------------------------  
 *    RAA278842
 *  -----------------------------------
 */

/**
 * chip soft reset
 *   R006[7] self-clear
 */
int tw8842_reset(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;
        
    if(state->is_dummy)
        return 0;

    WriteTW8842(client, 0xff, 0);
    ReadTW8842(client,0x06, &bTemp);
    WriteTW8842(client,0x06, bTemp | 0x80);
    return 0; 
}

/**
 * check VDLOSS flag
 *
 * R01E[6] VDLOSS_LVRX2 R LVDSRX2 video loss status
 * R01E[5] VDLOSS_LVRX1 R LVDSRX1 video loss status
 * R01E[3] VDLOSS_DTVB R DTVB video loss status
 * R01E[2] VDLOSS_DTVA R DTVA video loss status
 * R01E[1] VDLOSS_MIPIRX R MIPIRX video loss status
 * R01E[0] VDLOSS_DEC R Decoder video loss status
 */
int tw8842_check_vdloss(struct tw8842_state *state, int input)
{
    struct i2c_client *client = state->client;
    u8 bTemp;
    u8 mask;

    if(state->is_dummy) {
        return 0;
    }
    
    switch(input) {
    case TW8842_CSI2_AFE_SINK:      mask=0x01; break;
    case TW8842_CSI2_MIPIRX_SINK:   mask=0x02; break;
    case TW8842_CSI2_DTVA_SINK:     mask=0x04; break;
    case TW8842_CSI2_DTVB_SINK:     mask=0x08; break;
    case TW8842_CSI2_LVDSRX1_SINK:  mask=0x20; break;
    case TW8842_CSI2_LVDSRX2_SINK:  mask=0x40; break;
    case TW8842_CSI2_SOURCE:
    default:
        bk_pr_err("Err %s invalid input\n",__func__);
        return 1;
    }
    
    WriteTW8842(client, 0xFF, 0x00);
    ReadTW8842(client, 0x1E, &bTemp);
    bTemp &= mask;
    if(bTemp) {
        bk_pr_debug("Err %s mipirx vdloss. Need set_format\n",__func__);
        return 1;
    }
    return 0;
}

/**
 * wait Non-VDLoss
 */
int tw8842_check_vdloss_wait(struct tw8842_state *state, int input, int wait)
{
    struct i2c_client *client = state->client;
    int i;
    volatile u8 bTemp;
    u8 mask;

    if(state->is_dummy) {
        return 0;
    }
    
    switch(input) {
    case TW8842_CSI2_AFE_SINK:      mask=0x01; break;
    case TW8842_CSI2_MIPIRX_SINK:   mask=0x02; break;
    case TW8842_CSI2_DTVA_SINK:     mask=0x04; break;
    case TW8842_CSI2_DTVB_SINK:     mask=0x08; break;
    case TW8842_CSI2_LVDSRX1_SINK:  mask=0x20; break;
    case TW8842_CSI2_LVDSRX2_SINK:  mask=0x40; break;
    case TW8842_CSI2_SOURCE:
    default:
        bk_pr_err("Err %s invalid input\n",__func__);
        return 1;
    }
    
    WriteTW8842(client, 0xFF, 0x00);
    for(i=0; i < wait; i++) {
        ReadTW8842(client, 0x1E, (u8 *)&bTemp);
        bTemp &= mask;
        if(bTemp ==0) {
            bk_pr_debug("%s(,%d,) loop:%d success.\n",__func__,input, i);
            return 0;
        }
        /* 10us~20ms use usleep_range() */
        usleep_range(100,200);        
    }
    /* timeout */
    return 2;
}



/**
 * update DTV registers
 * DTVA R050[]..R05B[]
 * DTVB R0B0[]..R0BB[]
 *
 * related tables 
 *  tw8842_regs_DTVA_RGB24[]
 *  tw8842_regs_DTVA_YUV8_2x[]
 *  tw8842_regs_DTVA_YUV16[]
 *  tw8842_regs_DTVB_RGB24[]
 *  tw8842_regs_DTVB_YUV8_2x[]
 *  tw8842_regs_DTVB_YUV16[]
 */
int tw8842_setup_dtv_regs(struct tw8842_state *state, int is_dc_b, struct v4l2_mbus_framefmt *format)
{
    struct i2c_client *client = state->client;
    struct reg_value *dtv_regs = NULL;
    int dtv_reg_size=0;
    u8 bTemp;

    if(state->is_dummy) {
        return 0;
    }

    if(is_dc_b == DAUGHTER_CARD_A) {
        switch(format->code) {
        case MEDIA_BUS_FMT_RGB888_1X24:
            dtv_regs = tw8842_regs_DTVA_RGB24;
            dtv_reg_size =ARRAY_SIZE(tw8842_regs_DTVA_RGB24);
            bk_pr_debug("download DTVA RGB888_1X24 size:%d\n",dtv_reg_size);
            break;
        case MEDIA_BUS_FMT_UYVY8_2X8:
            dtv_regs = tw8842_regs_DTVA_YUV8_2x;
            dtv_reg_size =ARRAY_SIZE(tw8842_regs_DTVA_YUV8_2x);
            bk_pr_debug("download DTVA UYVY8_2X16 size:%d\n",dtv_reg_size);        
            break;
        case MEDIA_BUS_FMT_UYVY8_1X16:
        default:
            dtv_regs = tw8842_regs_DTVA_YUV16;
            dtv_reg_size =ARRAY_SIZE(tw8842_regs_DTVA_YUV16);
            bk_pr_debug("download DTVA UYVY8_1X16 size:%d\n",dtv_reg_size);
            break;                        
        }
    }
    else {
        switch(format->code) {
        case MEDIA_BUS_FMT_RGB888_1X24:
            dtv_regs = tw8842_regs_DTVB_RGB24;
            dtv_reg_size =ARRAY_SIZE(tw8842_regs_DTVB_RGB24);
            bk_pr_debug("download DTVB RGB888_1X24 size:%d\n",dtv_reg_size);
            break;
        case MEDIA_BUS_FMT_UYVY8_2X8:
            dtv_regs = tw8842_regs_DTVB_YUV8_2x;
            dtv_reg_size =ARRAY_SIZE(tw8842_regs_DTVB_YUV8_2x);
            bk_pr_debug("download DTVB UYVY8_2X16 size:%d\n",dtv_reg_size);
            break;
        case MEDIA_BUS_FMT_UYVY8_1X16:
        default:
            dtv_regs = tw8842_regs_DTVB_YUV16;
            dtv_reg_size =ARRAY_SIZE(tw8842_regs_DTVB_YUV16);
            bk_pr_debug("download DTVB UYVY8_1X16 size:%d\n",dtv_reg_size);
            break;                        
        }
    }
    if(dtv_reg_size) {
        WriteTW8842S(client, dtv_regs, dtv_reg_size);
        if(format->field == V4L2_FIELD_INTERLACED
        || format->field == V4L2_FIELD_ALTERNATE) {
            WriteTW8842(client, 0xFF, 0);
            ReadTW8842(client, 0xB0, &bTemp);
            WriteTW8842(client, 0xB0, bTemp | 0x80);
        }
        //BKFYI. If you are using 1080I, update R054[] or R0B4[].
        //       Current is only for 480I and 576I.
    }
    
    return 0;
}

/**
 * Control DTV polarity
 *
 *        DTVA    DTVB
 *   hPol R050[2] R0B0[2]
 *   vPol R050[1] R0B0[1]
 *
 * related SIL9135 Register
 *  R55[0] Input  hPol R55[1] Input vPol
 *  R48[6] Invert hPol R48[7] Invert vPol
 * Note. Do not invert Pol on SIL9135.
 */
int tw8842_setup_dtv_polarity(struct tw8842_state *state, int is_dc_b, struct v4l2_bt_timings *bt)
{
    struct i2c_client *client = state->client;
    int hPol=0;
    int vPol=0;
    u8 reg;
    u8 bTemp;
    
    if(bt->polarities & V4L2_DV_HSYNC_POS_POL)
        hPol = 1; //negative
    
    if(bt->polarities & V4L2_DV_VSYNC_POS_POL)
        vPol = 1; //negative

    if(is_dc_b == DAUGHTER_CARD_A) {
        reg = 0x50;
    }
    else {
        reg = 0xB0;
    }

    WriteTW8842(client, 0xFF, 0x00);
    ReadTW8842(client, reg, &bTemp);
    bTemp &= ~0x06;
    if(hPol==0) bTemp |= 0x04;
    if(vPol==0) bTemp |= 0x02;
    WriteTW8842(client, reg, bTemp);    

    return 0;
}

/**
 * Control LVDSRX polarity
 *
 *        LVDSRX1 LVDSRX2
 *   hPol R649[5] R659[5]
 *   vPol R649[4] R659[4]
 *
 * related SIL9135 Register
 *  R55[0] Input  hPol R55[1] Input vPol
 *  R48[6] Invert hPol R48[7] Invert vPol
 * Note. Do not invert Pol on SIL9135.
 */
int tw8842_setup_lvdsrx_polarity(struct tw8842_state *state, int is_lvdsrx2, struct v4l2_bt_timings *bt)
{
    struct i2c_client *client = state->client;
    int hPol=0;
    int vPol=0;
    u8 reg;
    u8 bTemp;
    
    if(bt->polarities & V4L2_DV_HSYNC_POS_POL)
        hPol = 1; //negative
    
    if(bt->polarities & V4L2_DV_VSYNC_POS_POL)
        vPol = 1; //negative

    if(is_lvdsrx2) {
        reg = 0x59;
    }
    else {
        reg = 0x49;
    }

    WriteTW8842(client, 0xFF, 6);
    ReadTW8842(client, reg, &bTemp);
    bTemp &= ~0x30;
    if(hPol==0) bTemp |= 0x20;
    if(vPol==0) bTemp |= 0x10;
    WriteTW8842(client, reg, bTemp);    

    return 0;
}


/**
 *
 * R040[3:0] IPSEL_1. VP1 input source selection.
 *  0 = Decoder
 *  1 = MIPIRX
 *  2 = DTV-A
 *  4 = DTV-B
 *  6 = LVDSRX1 (Single/Dual Pixel) 
 *  7 = LVDSRX2 (Single Pixel)
 */
int tw8842_scaler_set_input(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

    if(state->is_dummy) {
        return 0;
    }

    WriteTW8842(client, 0xff, 0);
    ReadTW8842(client,0x40, &bTemp);
    bTemp &= 0xF0;
    switch(state->tx.input) {
    case TW8842_CSI2_AFE_SINK:         bTemp |= 0x00;    break;
    case TW8842_CSI2_MIPIRX_SINK:     bTemp |= 0x01;    break;
    case TW8842_CSI2_DTVA_SINK:     bTemp |= 0x02;    break;
    case TW8842_CSI2_DTVB_SINK:     bTemp |= 0x04;    break;
    case TW8842_CSI2_LVDSRX1_SINK:     bTemp |= 0x06;    break;
    case TW8842_CSI2_LVDSRX2_SINK:     bTemp |= 0x07;    break;
    default: 
        return 1;        
    }
    WriteTW8842(client, 0x40, bTemp);

    return 0;
}


/**
 * update Scaler registers
 * only for 1080P Panel
 *
 *          UYVY8_1X16          RGB888_1X24     UYVY8_2X8   
 *  480I    Scaler_480I_16      No table        Scaler_480I_8
 *  576I    Need to implement  
 *  480P    Scaler_480P         Scaler_480P     Scaler_480P_8
 *  576P    Need to implement
 *  720P    Scaler_720P         Scaler_720P     Scaler_720P_8
 * 1080P    Scaler_1080P        Scaler_1080P    Scaler_1080P_8
 *
 *
 * R041[]..R049[]
 * R202[]..R21D[]
 */
int tw8842_setup_scaler_regs(struct tw8842_state *state, int input)
{
    struct i2c_client *client = state->client;
    struct reg_value *scaler_regs = NULL;
    int scaler_reg_size=0;
    
    struct v4l2_mbus_framefmt *format;
    struct tw8842_meas *meas;
    struct v4l2_bt_timings *bt;

    u8  bTemp;
    u16 wTemp;
    u32 lTemp;
    
    
    if(state->is_dummy) {
        return 0;
    }

    switch(input) {
    case TW8842_CSI2_MIPIRX_SINK:
        format  = &state->mipirx.format;
        meas    = &state->mipirx.meas;
        bt      = &state->mipirx.timings.bt;
        break;
    case TW8842_CSI2_DTVA_SINK:
        format  = &state->dtva.format;
        meas    = &state->dtva.meas;
        bt      = &state->dtva.timings.bt;
        break;
    case TW8842_CSI2_DTVB_SINK:
        format  = &state->dtvb.format;
        meas    = &state->dtvb.meas;
        bt      = &state->dtvb.timings.bt;
        break;
    case TW8842_CSI2_LVDSRX1_SINK:
        format  = &state->lvdsrx1.format;
        meas    = &state->lvdsrx1.meas;
        bt      = &state->lvdsrx1.timings.bt;
        break;
    case TW8842_CSI2_LVDSRX2_SINK:
        format  = &state->lvdsrx2.format;
        meas    = &state->lvdsrx2.meas;
        bt      = &state->lvdsrx2.timings.bt;
        break;
    case TW8842_CSI2_AFE_SINK:
    default:    
        bk_pr_err("Err %s Invalid input [%d]\n",__func__, input);
        return 1;       
    }        

    if(format->width==720) {
        if(format->field != V4L2_FIELD_NONE) {
            if(format->height==576) { /* 576I */
                if(format->code == MEDIA_BUS_FMT_UYVY8_1X16) {
                    scaler_regs = tw8842_regs_Scaler_576I_16;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_576I_16);
                    bk_pr_debug("%s 576I UYVY8_1X16 %d\n",__func__,
                        scaler_reg_size);
                }
                else {
                    scaler_regs = tw8842_regs_Scaler_576I_8;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_576I_8);
                    bk_pr_debug("%s 576I UYVY8_2X8 %d\n",__func__,
                        scaler_reg_size);
                    bk_pr_err("Err %s I don't have 576I UYVY8_2X8.\n",__func__);
                }
            }
            else { /* 480I */  
                if(format->code == MEDIA_BUS_FMT_UYVY8_1X16) {
                    scaler_regs = tw8842_regs_Scaler_480I_16;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_480I_16);
                    bk_pr_debug("%s 480I UYVY8_1X16 %d\n",__func__,
                        scaler_reg_size);
                }
                else {
                    scaler_regs = tw8842_regs_Scaler_480I_8;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_480I_8);
                    bk_pr_debug("%s 480I UYVY8_2X8 %d\n",__func__,
                        scaler_reg_size);
                }
            }
        }
        else {
            if(format->height==576) { /* 576P */                
                if(format->code == MEDIA_BUS_FMT_UYVY8_1X16
                || format->code == MEDIA_BUS_FMT_RGB888_1X24) {
                    scaler_regs = tw8842_regs_Scaler_576P;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_576P);
                    bk_pr_debug("%s 576P %d\n",__func__,
                        scaler_reg_size);
                }
                else {
                    scaler_regs = tw8842_regs_Scaler_576P_8;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_576P_8);
                    bk_pr_debug("%s 480P UYVY8_2X8 %d\n",__func__,
                        scaler_reg_size);
                    bk_pr_err("Err %s I don't have 576P UYVY8_2X8.\n",__func__);
                }             
            }
            else { /* 480P */  
                if(format->code == MEDIA_BUS_FMT_UYVY8_1X16
                || format->code == MEDIA_BUS_FMT_RGB888_1X24) {
                    scaler_regs = tw8842_regs_Scaler_480P;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_480P);
                    bk_pr_debug("%s 480P %d\n",__func__,
                        scaler_reg_size);
                }
                else {
                    scaler_regs = tw8842_regs_Scaler_480P_8;
                    scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_480P_8);
                    bk_pr_debug("%s 480P UYVY8_2X8 %d\n",__func__,
                        scaler_reg_size);
                }             
            }
        }
    }
    else if(format->height==720) {  /* 720P */
        if(format->code == MEDIA_BUS_FMT_UYVY8_1X16
        || format->code == MEDIA_BUS_FMT_RGB888_1X24) {
            scaler_regs = tw8842_regs_Scaler_720P;
            scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_720P);
            bk_pr_debug("%s 720P %d\n",__func__,
                    scaler_reg_size);
        }
        else if(format->code == MEDIA_BUS_FMT_UYVY8_2X8) {
            scaler_regs = tw8842_regs_Scaler_720P_8;
            scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_720P_8);
            bk_pr_debug("%s 720P UYVY8_2X8 %d\n",__func__,
                    scaler_reg_size);
        }    
    }
    else if(format->height==1080) { /* 1080P */
        if(format->code == MEDIA_BUS_FMT_UYVY8_1X16
        || format->code == MEDIA_BUS_FMT_RGB888_1X24) {
            scaler_regs = tw8842_regs_Scaler_1080P;
            scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_1080P);
            bk_pr_debug("%s 1080P %d\n",__func__,
                    scaler_reg_size);
        }
        else if(format->code == MEDIA_BUS_FMT_UYVY8_2X8) {
            scaler_regs = tw8842_regs_Scaler_1080P_8;
            scaler_reg_size=ARRAY_SIZE(tw8842_regs_Scaler_1080P_8);
            bk_pr_debug("%s 1080P UYVY8_2X8 %d\n",__func__,
                    scaler_reg_size);
        }    
    }
    
    if(scaler_regs)
        WriteTW8842S(client, scaler_regs, scaler_reg_size);                

    tw8842_scaler_set_input(state);


    /* PostProcess */
    if(format->code == MEDIA_BUS_FMT_RGB888_1X24) {
        /* Enable RGB to YUV */
        WriteTW8842(client, 0xFF, 0x00);
        ReadTW8842(client, 0x41, &bTemp);
        WriteTW8842(client, 0x41, bTemp | 0x01);
    }
    
    if(state->tx.input == TW8842_CSI2_MIPIRX_SINK) {    
        /* remove input hCrop */
        WriteTW8842(client, 0xFF, 0x00);
        ReadTW8842(client, 0x41, &bTemp);
        WriteTW8842(client, 0x41, bTemp & ~0x10);
    }

    if(meas != NULL && meas->valid) {        
        /* update Scaler 
           R042[]R043[] = meas->hStart
           R046[]R047[] = meas->vStart
           R21C[]R21D[] = (vsync+vbackporth) * 1080 / height
           if mipirx    = (meas->vStart) * 1080 / height
        */
        wTemp = meas->hStart;
        WriteTW8842(client, 0xFF, 0);
        ReadTW8842(client, 0x42, &bTemp);
        bTemp &= 0xE0;
        bTemp |= (wTemp >> 8);
        WriteTW8842(client, 0x42, bTemp);
        WriteTW8842(client, 0x43, (wTemp & 0x00FF));
        bk_pr_debug("meas->valid R042R043=%d\n",wTemp);
                        
        wTemp = meas->vStart;
        //WriteTW8842(client, 0xFF, 0);
        ReadTW8842(client, 0x46, &bTemp);
        bTemp &= 0xE0;
        bTemp |= (wTemp >> 8);
        WriteTW8842(client, 0x46, bTemp);
        WriteTW8842(client, 0x47, (wTemp & 0x00FF));
        bk_pr_debug("meas->valid R046R047=%d\n",wTemp);

        if(input == TW8842_CSI2_MIPIRX_SINK) {
            lTemp = meas->vStart;
            if(bt->interlaced) {
                //BKFYI.  Just make it double, because format->height is 480 or 576. 
                lTemp += meas->vStart;
            }                
        }
        else {
            lTemp  = bt->vsync;          
            lTemp += bt->vbackporch;
            if(bt->interlaced) {
                lTemp += bt->il_vsync;
                lTemp += bt->il_vbackporch;
            }
        }
        lTemp *= 1080;
        lTemp /= format->height;
        WriteTW8842(client, 0xFF, 2);
        ReadTW8842(client, 0x1C, &bTemp);
        bTemp &= 0xFC;
        bTemp |= (lTemp >> 8);
        WriteTW8842(client, 0x1C, bTemp);
        WriteTW8842(client, 0x1D, (lTemp & 0x00FF));
        bk_pr_debug("meas->valid R21CR21D=%d\n",(u16)lTemp);
    }
    return 0;
}




/**
 *
 * R660[3:0] IPSEL_MP. MIPITX input source selection.
 *  0 = Decoder
 *  1 = MIPIRX
 *  2 = DTV-A
 *  4 = DTV-B
 *  6 = LVDSRX1 (Single/Dual Pixel) 
 *  7 = LVDSRX2 (Single Pixel)
 */
int tw8842_mipi_set_input(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

    if(state->is_dummy) {
        return 0;
    }

    WriteTW8842(client, 0xff, 6);
    ReadTW8842(client,0x60, &bTemp);
    bTemp &= 0xF0;
    switch(state->tx.input) {
    case TW8842_CSI2_AFE_SINK:         bTemp |= 0x00;    break;
    case TW8842_CSI2_MIPIRX_SINK:     bTemp |= 0x01;    break;
    case TW8842_CSI2_DTVA_SINK:     bTemp |= 0x02;    break;
    case TW8842_CSI2_DTVB_SINK:     bTemp |= 0x04;    break;
    case TW8842_CSI2_LVDSRX1_SINK:     bTemp |= 0x06;    break;
    case TW8842_CSI2_LVDSRX2_SINK:     bTemp |= 0x07;    break;
    default: 
        return 1;        
    }
    WriteTW8842(client, 0x60, bTemp);

    return 0;
}



/*-------------------------------------------------------------------
 * mipi tx power on/off.
 * R670[7] PD_MIPI  1= Power-down MIPI, 0= Normal operation
 */
int tw8842_mipi_power(struct tw8842_state *state, bool on)
{
    struct i2c_client *client = state->client;
    u8 reg;

    if(state->is_dummy) {
        return 0;
    }
    
    WriteTW8842(client, 0xff, 6);
    ReadTW8842(client, 0x70, &reg);
    if(on) reg &= ~0x80;
    else   reg |=  0x80;
    WriteTW8842(client, 0x70, reg);

    return 0;
}

/**
 * mipi tx power OFF->ON
 * same effect as tw8842_mipi_reset_offon()
 */
void tw8842_mipi_power_offon(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

    if(state->is_dummy) {
        return;
    }

    WriteTW8842(client, 0xff, 6);
    ReadTW8842(client, 0x70, &bTemp);
    WriteTW8842(client, 0x70, bTemp |  0x80); 
    WriteTW8842(client, 0x70, bTemp & ~0x80);
}

/**
 * reset MIPI TX
 * @param flag_set 
 *      1 is ON 
 * R673[0] MIPI_SRSTB
 *   0 = Assert soft-reset to the MIPI module without affecting registers
 *   1 = Normal operation
 */
int tw8842_mipi_reset(struct tw8842_state *state, int flag_set)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

    if(state->is_dummy) {
        return 0;
    }

    WriteTW8842(client, 0xff, 6); 
    ReadTW8842(client, 0x73, &bTemp);
    if(flag_set)    bTemp |=  0x01;
    else            bTemp &= ~0x01;    
    WriteTW8842(client, 0x73, bTemp); 

    return 0; 
}

/**
 * mipi tx reset OFF->ON
 * same effect as tw8842_mipi_power_offon()
 */
void tw8842_mipi_reset_offon(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

    if(state->is_dummy) {
        return;
    }

    WriteTW8842(client, 0xff, 6);
    ReadTW8842(client, 0x73, &bTemp);
    WriteTW8842(client, 0x73, bTemp & ~0x01); 
    WriteTW8842(client, 0x73, bTemp |  0x01); 
}

/**
 * set mipi virtial channel
 *
 * R670[7]      PD_MIPI. 0 = Normal operation
 * R67F[1:0]
 */
int tw8842_mipi_set_virtual_channel(struct tw8842_state *state, unsigned int vc)
{
    struct i2c_client *client = state->client;
    u8 bTemp;
    
    if(state->is_dummy) {
        return 0;
    }        

    WriteTW8842(client, 0xFF, 6);    
    ReadTW8842(client, 0x70, &bTemp);
    if((bTemp & 0x80) ==0) {
        bk_pr_err("Err Do not change VC on PD_MIPI\n");
        return 1;
    }
    ReadTW8842(client, 0x7F, &bTemp);
    bTemp &= 0xFC;
    WriteTW8842(client, 0x7F, bTemp | vc);

    return 0;
}
/**
 * set mipi continus clock
 *
 * R670[7] PD_MIPI. 0 = Normal operation
 * R677[8] HSCK_FSFE 1:high-speed clock to be always on between FS and FE
 * R67F[3] HSCK_ALWAYS_ON 1:high-speed clock to be always on (continus High Speed clock mode)
 */
int tw8842_mipi_set_continous_clock(struct tw8842_state *state, unsigned int clock)
{
    struct i2c_client *client = state->client;
    u8 bTemp;
    
    if(state->is_dummy) {
        return 0;
    }        

    WriteTW8842(client, 0xFF, 6);    
    ReadTW8842(client, 0x70, &bTemp);
    if((bTemp & 0x80) ==0) {
        bk_pr_err("Err Do not change clock on PD_MIPI\n");
        return 1;
    }
    //BKFYI. We are not using R677[7].
    //ReadTW8842(client, 0x77, &bTemp);
    //if(clock) bTemp |= 0x80;
    //else      bTemp &= 0x7F;
    //WriteTW8842(client, 0x77, bTemp);

    ReadTW8842(client, 0x7F, &bTemp);
    if(clock) bTemp |= 0x08;
    else      bTemp &= 0xF7;
    WriteTW8842(client, 0x7F, bTemp);

    return 0;
}


/**
 * Check MIPI_ON status
 *
 * R694[7]  MIPI_ON.  1= when MIPI output is operational
 */
int tw8842_mipi_check_MipiOn(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    volatile u8 bTemp;
    int i;

    if(state->is_dummy) {
        return 0;
    }
    
    WriteTW8842(client, 0xff, 6);
    /* wait---max 100ms */
    for(i=0; i < 1000; i++) {
        ReadTW8842(client,0x94, (u8 *)&bTemp);
        bTemp &= 0x80;
        if(bTemp) {
            if(i) {
                bk_pr_debug("Warning %s success at %d\n", __func__, i); 
            }
            return 0;
        }            
        usleep_range(100,200);            
    }
    return 1;
}

/**
 * Wait 1 frame to get the stable image.
 * interlace need 2 fields
 */
int tw8842_wait_1_frame(struct tw8842_state *state, struct v4l2_subdev_frame_interval *fi)
{
    u32 denominator;
        
    if(fi->interval.numerator != 100) {
        bk_pr_err("Err %s invalid numerator [%d]\n",__func__,fi->interval.numerator);
        return 1;
    }
    denominator = fi->interval.denominator;
    
    if(denominator == 6000
    || denominator == 5994) {
        usleep_range(16600,16700);
    }
    if(denominator == 5000) {
        usleep_range(20000,20100);
    }
    if(denominator == 3000) {
        usleep_range(33300,33400);
    }
    if(denominator == 2500) {
        usleep_range(40000,40100);
    }
    return 0;
}




//-------------------------------------------------------------

//ref: include/uapi/linux/v4l2-dv-timings.h
//-------------------------------------------------------------
struct tw8842_video_standards {
    char desc[32];
    u8 vid_std;
    u8 mipi_lane;
    struct v4l2_dv_timings timings;
    u32 numerator;
    u32 denominator; 
    u16 media_bus_fmt;

    struct reg_value *pRegTbl;
    int RegTblSize;
};

static const struct tw8842_video_standards tw8842_prim_mode_cea[] = {
{ "auto", 0x01, 1,   
    V4L2_DV_BT_CEA_640X480P59_94, 1, 60, MEDIA_BUS_FMT_UYVY8_1X16,   
    NULL,0}, 
//-------------------------------------------------------------------
{ "480I_YUV1", 0x06, 1, 
    V4L2_DV_BT_CEA_720X480I59_94, 1,30, MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_480I_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_480I_MIPI_YUV1)},
/* double pixel 1440x480 */
{ "480IX2_I16_YUV1", 0x06, 1, 
    V4L2_DV_BT_CEA_1440X480I59_94, 1,30,   MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_480IX2_I16_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_480IX2_I16_MIPI_YUV1)},
{ "480IX2_I8_YUV1", 0x06,1,
    V4L2_DV_BT_CEA_1440X480I59_94, 1,30,  MEDIA_BUS_FMT_UYVY8_2X8,    
    tw8842_regs_480IX2_I8_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_480IX2_I8_MIPI_YUV1)},
//-------------------------------------------------------------------
{ "576I_YUV1", 21, 1,
    V4L2_DV_BT_CEA_720X576I50, 1,25, MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_576I_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_576I_MIPI_YUV1)},
/* double pixel 1440x576 */
{ "576IX2_I16_YUV1", 21, 1,
    V4L2_DV_BT_CEA_1440X576I50, 1,25,   MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_576IX2_I16_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_576IX2_I16_MIPI_YUV1)},
//{ "576IX2_I8_YUV1", 21, 1,
//    V4L2_DV_BT_CEA_1440X576I50, 1,25,  MEDIA_BUS_FMT_UYVY8_2X8,    
//    tw8842_regs_576IX2_I8_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_576IX2_I8_MIPI_YUV1)},

//-------------------------------------------------------------------
{ "480P YUV 1", 0x02, 1,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_480P_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_480P_MIPI_YUV1)},
{ "480P YUV 2", 0x02, 2,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_480P_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_480P_MIPI_YUV2)},
{ "480P YUV 4", 0x02, 4,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_480P_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_480P_MIPI_YUV4)},
{ "480P RGB 1", 0x02, 1,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_480P_MIPI_RGB1, ARRAY_SIZE(tw8842_regs_480P_MIPI_RGB1)},
{ "480P RGB 2", 0x02, 2,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_480P_MIPI_RGB2, ARRAY_SIZE(tw8842_regs_480P_MIPI_RGB2)},
{ "480P RGB 3", 0x02, 3,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_480P_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_480P_MIPI_RGB3)},
{ "480P RGB 4", 0x02, 4,
    V4L2_DV_BT_CEA_720X480P59_94, 1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_480P_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_480P_MIPI_RGB4)},
//-------------------------------------------------------------------
{ "576P YUV 1", 17, 1,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_576P_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_576P_MIPI_YUV1)},
{ "576P YUV 2", 17, 2,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_576P_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_576P_MIPI_YUV2)},
{ "576P YUV 4", 17, 4,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_576P_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_576P_MIPI_YUV4)},
{ "576P RGB 1", 17, 1,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_RGB888_1X24,    
    tw8842_regs_576P_MIPI_RGB1, ARRAY_SIZE(tw8842_regs_576P_MIPI_RGB1)},
{ "576P RGB 2", 17, 2,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_RGB888_1X24,    
    tw8842_regs_576P_MIPI_RGB2, ARRAY_SIZE(tw8842_regs_576P_MIPI_RGB2)},
{ "576P RGB 3", 17, 3,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_RGB888_1X24,    
    tw8842_regs_576P_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_576P_MIPI_RGB3)},
{ "576P RGB 4", 17, 4,
    V4L2_DV_BT_CEA_720X576P50, 1,50,  MEDIA_BUS_FMT_RGB888_1X24,    
    tw8842_regs_576P_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_576P_MIPI_RGB4)},
//-------------------------------------------------------------------
{ "720P YUV 1", 4, 1, /* CSI2 clock is 1188MHz. TW8842 Max is 1.2GHz H3 is 1.5GHz */
    V4L2_DV_BT_CEA_1280X720P60,   1,60,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_720P_MIPI_YUV1)},
{ "720P YUV 2", 4, 2,
    V4L2_DV_BT_CEA_1280X720P60,   1,60,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_720P_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_720P_MIPI_YUV2)},
{ "720P YUV 4", 4, 4,
    V4L2_DV_BT_CEA_1280X720P60,   1,60,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_720P_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_720P_MIPI_YUV4)},
{ "720P RGB 2", 4, 2,
    V4L2_DV_BT_CEA_1280X720P60,   1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_720P_MIPI_RGB2, ARRAY_SIZE(tw8842_regs_720P_MIPI_RGB2)},
{ "720P RGB 3", 4, 3,
    V4L2_DV_BT_CEA_1280X720P60,   1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_720P_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_720P_MIPI_RGB3)},
{ "720P RGB 4", 4, 4,
    V4L2_DV_BT_CEA_1280X720P60,   1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_720P_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_720P_MIPI_RGB4)},
//-------------------------------------------------------------------
{ "1080P YUV 2", 16, 2, /* CSI2 clock is 1188MHz. TW8842 Max is 1.2GHz H3 is 1.5GHz */
    V4L2_DV_BT_CEA_1920X1080P60,  1,60, MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_1080P_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_1080P_MIPI_YUV2)},
{ "1080P YUV 4", 16, 4,   
    V4L2_DV_BT_CEA_1920X1080P60,  1,60,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_1080P_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_1080P_MIPI_YUV4)},
{ "1080P RGB 3", 16, 3, /* CSI2 clock is 1188MHz. TW8842 Max is 1.2GHz H3 is 1.5GHz */
    V4L2_DV_BT_CEA_1920X1080P60,  1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_1080P_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_1080P_MIPI_RGB3)},
{ "1808P RGB 4", 16, 4,
    V4L2_DV_BT_CEA_1920X1080P60,  1,60,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_1080P_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_1080P_MIPI_RGB4)},
//-------------------------------------------------------------------
{ "720P30_37M YUV 1", 63, 1, 
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30_37M_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_YUV1) }, 
{ "720P30_37M YUV 2", 63, 2, 
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30_37M_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_YUV2) }, 
{ "720P30_37M YUV 4", 63, 4, 
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30_37M_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_YUV4) }, 
{ "720P30_37M RGB 1", 63, 1,
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_37M_MIPI_RGB1, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_RGB1) }, 
{ "720P30_37M RGB 2", 63, 2,
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_37M_MIPI_RGB2, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_RGB2) }, 
{ "720P30_37M RGB 3", 63, 3,
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_37M_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_RGB3) }, 
{ "720P30_37M RGB 4", 63,  4,
    V4L2_DV_BT_CEA_1280X720P30_37M,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_37M_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_720P30_37M_MIPI_RGB4) }, 
//-------------------------------------------------------------------
{ "720P30 YUV 1", 62, 1, 
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_720P30_MIPI_YUV1) }, 
{ "720P30 YUV 2", 62, 2, 
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_720P30_MIPI_YUV2) }, 
{ "720P30 YUV 4", 62, 4, 
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_720P30_MIPI_YUV4) }, 
{ "720P30 RGB 2", 62, 2,
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_MIPI_RGB2, ARRAY_SIZE(tw8842_regs_720P30_MIPI_RGB2) }, 
{ "720P30 RGB 3", 62, 3,
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_720P30_MIPI_RGB3) }, 
{ "720P30 RGB 4", 62,  4,
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_720P30_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_720P30_MIPI_RGB4) }, 
//-------------------------------------------------------------------
{ "720P30R YUV 1", 64, 1,
    V4L2_DV_BT_CEA_1280X720P30,   1,30, MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30R_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_720P30R_MIPI_YUV1)},
{ "720P30R YUV 2", 64, 2, 
    V4L2_DV_BT_CEA_1280X720P30,   1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_720P30R_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_720P30R_MIPI_YUV2)},
//-------------------------------------------------------------------
{ "1080P30 YUV 1", 34, 1, /* CSI2 clock is 1188MHz. TW8842 Max is 1.2GHz H3 is 1.5GHz */
    V4L2_DV_BT_CEA_1920X1080P30,  1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_1080P30_MIPI_YUV1, ARRAY_SIZE(tw8842_regs_1080P30_MIPI_YUV1)},    
{ "1080P30 YUV 2", 34, 2, 
    V4L2_DV_BT_CEA_1920X1080P30,  1,30,  MEDIA_BUS_FMT_UYVY8_1X16,   
    tw8842_regs_1080P30_MIPI_YUV2, ARRAY_SIZE(tw8842_regs_1080P30_MIPI_YUV2)},    
{ "1080P30 YUV 4", 34, 4,
    V4L2_DV_BT_CEA_1920X1080P30,  1,30,  MEDIA_BUS_FMT_UYVY8_1X16,    
    tw8842_regs_1080P30_MIPI_YUV4, ARRAY_SIZE(tw8842_regs_1080P30_MIPI_YUV4)},    
{ "1080P30 RGB 2", 34, 2,
    V4L2_DV_BT_CEA_1920X1080P30,  1,30,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_1080P30_MIPI_RGB2, ARRAY_SIZE(tw8842_regs_1080P30_MIPI_RGB2) },
{ "1080P30 RGB 3", 34, 3,
    V4L2_DV_BT_CEA_1920X1080P30,  1,30,  MEDIA_BUS_FMT_RGB888_1X24,   
    tw8842_regs_1080P30_MIPI_RGB3, ARRAY_SIZE(tw8842_regs_1080P30_MIPI_RGB3) },
{ "1080P30 RGB 4", 34, 4,
    V4L2_DV_BT_CEA_1920X1080P30,  1,30,  MEDIA_BUS_FMT_RGB888_1X24,  
    tw8842_regs_1080P30_MIPI_RGB4, ARRAY_SIZE(tw8842_regs_1080P30_MIPI_RGB4) },
{} /*---LAST-----*/
};
    

/**
 * FInd Video Index
 *
 *  state->tx.input => set src on below.
 *  state->lanes
 *  state->fi means FPS
 *  state->src.format->width
 *  state->src.format->height
 *  state->src.format->field
 *  state->src.format->code     MEDIA_BUS_FMT_
 *  pixelclock 0 or value.
*/
static int find_video_index_by_items(struct tw8842_state *state, int input, u64 pixelclock)
{
    struct tw8842_video_standards *p;    
    struct v4l2_mbus_framefmt *src_format;
    struct v4l2_subdev_frame_interval *src_fi;    
    int index;
    int found;
    int max;
    u32 numerator, denominator;
    u32 width, height; 
    u32 interlaced;
    u32 pixelformat;
    u32 p_pixelformat;
    u32 lanes;
    char pixelformat_str[10];
        
    switch(input) {
    case TW8842_CSI2_AFE_SINK:
        src_format  = &state->afe.format;
        src_fi      = &state->afe.fi;
        break;
    case TW8842_CSI2_MIPIRX_SINK: 
        src_format  = &state->mipirx.format;
        src_fi      = &state->mipirx.fi;
        break;
    case TW8842_CSI2_DTVA_SINK: 
        src_format  = &state->dtva.format;
        src_fi      = &state->dtva.fi;
        break;
    case TW8842_CSI2_DTVB_SINK:         
        src_format  = &state->dtvb.format;
        src_fi      = &state->dtvb.fi;
        break;
    case TW8842_CSI2_LVDSRX1_SINK: 
        src_format  = &state->lvdsrx1.format;
        src_fi      = &state->lvdsrx1.fi;
        break;
    case TW8842_CSI2_LVDSRX2_SINK:
        src_format  = &state->lvdsrx2.format;
        src_fi      = &state->lvdsrx2.fi;
        break;
    case TW8842_CSI2_SOURCE:        
        src_format  = &state->tx.format;
        src_fi      = &state->tx.fi;
        break;        
    default:
        bk_pr_err("Err %s invalid input %d\n",__func__,input);
        return 0;
    }
    width  = src_format->width;
    height = src_format->height; 
    interlaced = (src_format->field == V4L2_FIELD_NONE ? 0:1);
    pixelformat = tw8842_convert_media_bus_fmt_to_pixelformat(src_format->code);
    lanes = state->tx.lane;
    
    tw8842_convert_pixelformat_to_str(pixelformat,pixelformat_str);    
    bk_pr_debug("%s search %dx%d%s %d/%dfps %lldHz format:%s lane:%d\n",
        __func__,
        width,height,interlaced ? "I":"P",
        src_fi->interval.numerator, src_fi->interval.denominator,
        pixelclock,
        pixelformat_str,
        lanes);

    tw8842_convert_interval_100(src_fi, &numerator, &denominator);

    max = ARRAY_SIZE(tw8842_prim_mode_cea);
    max -=1;
    for(index=0; index < max; index++) {
        p = (struct tw8842_video_standards *)&tw8842_prim_mode_cea[index];
        found=0;

        if(width == p->timings.bt.width
        && height == p->timings.bt.height
        && interlaced == p->timings.bt.interlaced)    
            found=1; /* found candidate */

        if(found) {
            p_pixelformat = tw8842_convert_media_bus_fmt_to_pixelformat(p->media_bus_fmt);
            if(pixelformat && (pixelformat != p_pixelformat))
                found=0; 
            if(lanes && (lanes != p->mipi_lane))
                found=0;            
            if(pixelclock && (pixelclock != p->timings.bt.pixelclock))
                found=0;
        
            if(p->numerator == 1)  {
                if(numerator != (p->numerator*100)
                || denominator != (p->denominator*100))
                    found=0;
            }
            else {
                if(numerator != (p->numerator)
                || denominator != (p->denominator))
                    found=0;
            }
        }

        if(found) {
            //bk_pr_debug("%s found index:%d %d/%d %lldHz\n",
            //    __func__,index,numerator,denominator,pixelclock);
            return index;
        }
    }

    /*Use round-up value without pixelclock-----------------------
        30000*100/1001 = 2997 => 2997+100 = 3097 => 3097/100 => 30 
        60000*100/1001 = 5994 => 5994/100 = 6094 => 6094/100 => 60 
    */
    denominator += 100;
    denominator /= 100;
    numerator = 1;

    max = ARRAY_SIZE(tw8842_prim_mode_cea);
    max -=1;
    for(index=0; index < max; index++) {
        p = (struct tw8842_video_standards *)&tw8842_prim_mode_cea[index];
        found=0;
        
        if(width == p->timings.bt.width
        && height == p->timings.bt.height
        && interlaced == p->timings.bt.interlaced)    
            found=1;

        if(found) {
            p_pixelformat = tw8842_convert_media_bus_fmt_to_pixelformat(p->media_bus_fmt);
            if(pixelformat && (pixelformat != p_pixelformat))
                found=0; 
            if(lanes && (lanes != p->mipi_lane))
                found=0;

            if(numerator != (p->numerator)
            || denominator != (p->denominator))
                found=0;
        }

        if(found) {
            //bk_pr_debug("%s found index:%d %d/%d\n",
            //    __func__,index,numerator,denominator);

            return index;
        }
    }

    bk_pr_err("%s return 0, max was %d\n", __func__, max);
    return 0;   

    
}

/**
 * fill dv_timing without pixelclock.
 * it will be called if user did not use '--set-dv-bt-timings'
 */
int tw8842_dtv_fill_dv_timings(struct tw8842_state *state, int input,
                     struct v4l2_dv_timings *timings)
{
    struct tw8842_video_standards *pVideoTable;
    int index;

    struct v4l2_mbus_framefmt *src_format;
    struct v4l2_subdev_frame_interval *src_fi;
    int *src_double_clocked;

    
    if (!timings) {
        pr_err("%s EINVAL\n", __func__);
        return -EINVAL;
    }
    
    memset(timings, 0, sizeof(struct v4l2_dv_timings));

    switch(input) {
    case TW8842_CSI2_AFE_SINK:
        src_format  = &state->afe.format;
        src_fi      = &state->afe.fi;
        src_double_clocked = &state->afe.double_clocked;
        break;
    case TW8842_CSI2_MIPIRX_SINK: 
        src_format  = &state->mipirx.format;
        src_fi      = &state->mipirx.fi;
        src_double_clocked = &state->mipirx.double_clocked;
        break;
    case TW8842_CSI2_DTVA_SINK: 
        src_format  = &state->dtva.format;
        src_fi      = &state->dtva.fi;
        src_double_clocked = &state->dtva.double_clocked;
        break;
    case TW8842_CSI2_DTVB_SINK:         
        src_format  = &state->dtvb.format;
        src_fi      = &state->dtvb.fi;
        src_double_clocked = &state->dtvb.double_clocked;
        break;
    case TW8842_CSI2_LVDSRX1_SINK: 
        src_format  = &state->lvdsrx1.format;
        src_fi      = &state->lvdsrx1.fi;
        src_double_clocked = &state->lvdsrx1.double_clocked;
        break;
    case TW8842_CSI2_LVDSRX2_SINK:
        src_format  = &state->lvdsrx2.format;
        src_fi      = &state->lvdsrx2.fi;
        src_double_clocked = &state->lvdsrx2.double_clocked;
        break;
    default:
        bk_pr_err("Err %s invalid input %d\n",__func__,input);
        return 1;
    }


    index = find_video_index_by_items(state, input, 0 /*pixelclock=0*/);        
    if(index==0) {
        pr_err("%s can not findout. %dx%d%s @%d/%d pixelclock=0 %s %dLane\n",
            __func__, 
            src_format->width, src_format->height, 
            src_format->field == V4L2_FIELD_NONE ? "P":"I",
            src_fi->interval.numerator,src_fi->interval.denominator,
            src_format->code == MEDIA_BUS_FMT_RGB888_1X24 ? "BGR24": \
            src_format->code == MEDIA_BUS_FMT_UYVY8_2X8 ? "UYVY8_2X8":"UYVY8_1X16",
            state->tx.lane);
        return -EINVAL; 
    }

    /* we do not have measure. We can not get double_clocked
       So, set as 1440x480 or 1440x576 to generate the double_clocked */
#if 0
    /* BKFYI:
        720x480I with MEDIA_BUS_FMT_UYVY8_2X8 can not be supported.
        use 1440x480I if you want the MEDIA_BUS_FMT_UYVY8_2X8 
        for example:
        [UYVY8_2X8/720x480 field:interlaced]
        [UYVY8_2X8/1440x480 field:interlaced]

        [UYVY8_1X16/720x480 field:interlaced]
        [UYVY8_1X16/1440x480 field:interlaced]
    */
#endif
    if(src_format->code == MEDIA_BUS_FMT_UYVY8_2X8) {
        if(src_format->width == 720) {
            *src_double_clocked = 1;
            index++;
        }
        if(src_format->width == 1440) {
            *src_double_clocked = 1;
        }
    }
    if(src_format->code == MEDIA_BUS_FMT_UYVY8_1X16) {
        if(src_format->width == 1440) {
            *src_double_clocked = 1;
        }
    }

    pVideoTable = (struct tw8842_video_standards *)&tw8842_prim_mode_cea[index];         
    *timings = pVideoTable->timings;
    bk_pr_debug("%s found index:%d [%s] %dx%d %lldHz\n",__func__,
        index, pVideoTable->desc, 
        timings->bt.width, timings->bt.height, timings->bt.pixelclock); 

    return 0;    
}


/**
 * update chip register
*/

/**
 * update AFE registers
 */
int tw8842_mipi_update_afe(struct tw8842_state *state)
{
    struct tw8842_afe *afe = &state->afe;
    struct i2c_client *client = state->client;
    v4l2_std_id std = afe->curr_norm;

    if(state->is_dummy) {
        return 0;
    }

    if(std & V4L2_STD_525_60) {
        bk_pr_debug("%s NTSC\n",__func__);
        WriteTW8842S(client, tw8842_regs_NTSC_VP1, ARRAY_SIZE(tw8842_regs_NTSC_VP1));
        WriteTW8842S(client, tw8842_regs_NTSC_MIPI, ARRAY_SIZE(tw8842_regs_NTSC_MIPI));
    }
    else {
        bk_pr_debug("%s PAL\n",__func__);
        WriteTW8842S(client, tw8842_regs_PAL_VP1, ARRAY_SIZE(tw8842_regs_PAL_VP1));
        WriteTW8842S(client, tw8842_regs_PAL_MIPI, ARRAY_SIZE(tw8842_regs_PAL_MIPI));
    }
    if(state->tx.vc_ch) {
        tw8842_mipi_set_virtual_channel(state, state->tx.vc_ch);
    }
    if(state->tx.continous_clock) {
        tw8842_mipi_set_continous_clock(state, state->tx.continous_clock);
    }

    return 0;
}




/**
 * update MIPI DPHY registers
 */
int tw8842_mipi_update_dtv(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    struct tw8842_video_standards *pVideoTable;
    struct v4l2_mbus_framefmt *src_format;  

    struct v4l2_mbus_framefmt *tx_format;
    struct v4l2_dv_timings *tx_timings;
    struct v4l2_subdev_frame_interval *tx_fi;
    struct tw8842_meas *meas;
    int *tx_double_clocked;

    u8 bTemp;
    u16 wTemp;
    int index;
    
    switch(state->tx.input) {
    case TW8842_CSI2_MIPIRX_SINK: 
        src_format  = &state->mipirx.format;
        break;
    case TW8842_CSI2_DTVA_SINK: 
        src_format  = &state->dtva.format;
        break;
    case TW8842_CSI2_DTVB_SINK:         
        src_format  = &state->dtvb.format;
        break;
    case TW8842_CSI2_LVDSRX1_SINK: 
        src_format  = &state->lvdsrx1.format;
        break;
    case TW8842_CSI2_LVDSRX2_SINK:
        src_format  = &state->lvdsrx2.format;
        break;
        
    case TW8842_CSI2_AFE_SINK:
    case TW8842_CSI2_SOURCE:
    default:
        bk_pr_err("Err %s invalid input %d\n",__func__,state->tx.input);
        return 1;
    }

    tx_format  = &state->tx.format;
    tx_timings = &state->tx.timings;
    tx_fi      = &state->tx.fi;
    tx_double_clocked = &state->tx.double_clocked;
    meas       = &state->tx.meas;
    
    //BKTODO200225 I have state->tx.timings.bt.pixelclock, I better using it on TX.
    // If you want to support V4L2_DV_BT_CEA_1280X720P30_37M, use pixelclock 
    index = find_video_index_by_items(state, TW8842_CSI2_SOURCE, tx_timings->bt.pixelclock); 
    if(index==0) {
        pr_err("%s can not findout. %dx%d%s @%d/%d pixelclock=%lld %s %dLane\n",
            __func__, 
            tx_format->width, tx_format->height, 
            tx_format->field == V4L2_FIELD_NONE ? "P":"I",
            tx_fi->interval.numerator,tx_fi->interval.denominator,
            tx_timings->bt.pixelclock,
            tx_format->code == MEDIA_BUS_FMT_RGB888_1X24 ? "BGR24": \
            tx_format->code == MEDIA_BUS_FMT_UYVY8_2X8 ? "UYVY8_2X8":"UYVY8_1X16",
            state->tx.lane);
    
        return -EINVAL; 
    }   
    
    //if(tx_double_clocked)
    //    index++;   

    pVideoTable = (struct tw8842_video_standards *)&tw8842_prim_mode_cea[index];         

    if(state->is_dummy) {
        bk_pr_debug("%s find_video_index:%d %s\n",__func__, index, pVideoTable->desc);
        return 0;
    }

    bk_pr_debug("%s download index:%d [%s]\n",__func__, index, pVideoTable->desc);

    tw8842_mipi_set_input(state);
    WriteTW8842S(client, pVideoTable->pRegTbl, pVideoTable->RegTblSize);
    if(pVideoTable->RegTblSize == 2) {
        bk_pr_err("Err %s. I don't have %s table.\n",__func__,pVideoTable->desc);
    }
    if(state->tx.vc_ch) {
        tw8842_mipi_set_virtual_channel(state, state->tx.vc_ch);
    }
    if(state->tx.continous_clock) {
        tw8842_mipi_set_continous_clock(state, state->tx.continous_clock);
    }



    /* Post processing */
    /* R661[4] Horizontal input cropping
       R662[1] YCbCr->RGB
       R662[0] RGB->YCbCr
    */
    if(state->tx.input == TW8842_CSI2_MIPIRX_SINK) {
        WriteTW8842(client, 0xFF, 0x06);
        ReadTW8842(client,0x61, &bTemp);
        WriteTW8842(client, 0x61, bTemp & ~0x10);
    }
        
    if(tx_format->code != src_format->code) {
        bk_pr_debug("Warning %s diff. code src:%x tx:%x\n",
            __func__,
            src_format->code, tx_format->code);
        if(src_format->code == MEDIA_BUS_FMT_RGB888_1X24
         && tx_format->code == MEDIA_BUS_FMT_UYVY8_1X16) {
            /* RGB to YUV */
            bk_pr_debug("CSC RGB->YUV\n");
            WriteTW8842(client, 0xFF, 0x06);
            ReadTW8842(client,0x62, &bTemp);
            WriteTW8842(client, 0x62, bTemp | 0x01);        
        }
    
        if(src_format->code == MEDIA_BUS_FMT_UYVY8_1X16
         && tx_format->code == MEDIA_BUS_FMT_RGB888_1X24) {
            /* YUV to RGB */
            bk_pr_debug("CSC YUV->RGB\n");
            WriteTW8842(client, 0xFF, 0x06);
            ReadTW8842(client,0x62, &bTemp);
            WriteTW8842(client, 0x62, bTemp | 0x02);
        }
    }

    if(meas->valid) {
        /* update VBP 
           R71C[]R71D[] = vsync + vbackporch -2
           if mipitx,   = meas->vStart
        */
        if(state->tx.input == TW8842_CSI2_MIPIRX_SINK) {
            wTemp = meas->vStart;
        }
        else {
            wTemp  = tx_timings->bt.vsync;
            wTemp += tx_timings->bt.vbackporch;
        }            
        wTemp -= 2;
        WriteTW8842(client, 0xFF, 7);
        ReadTW8842(client, 0x1C, &bTemp);
        bTemp &= 0xE0;
        bTemp |= (wTemp >> 8);
        WriteTW8842(client, 0x1C, bTemp);
        WriteTW8842(client, 0x1D, (wTemp & 0x00FF));
        bk_pr_debug("meas->valid R71CR71D=%d\n",wTemp);
        
 
        /* update MIPI crop 
           R664[]R665[] = hsync + hbackporch
           R668[]R669[] = meas->vStart
        */
        wTemp =  tx_timings->bt.hsync;
        wTemp += tx_timings->bt.hbackporch;
        WriteTW8842(client, 0xFF, 6);
        ReadTW8842(client, 0x64, &bTemp);
        bTemp &= 0xE0;
        bTemp |= (wTemp >> 8);
        WriteTW8842(client, 0x64, bTemp);
        WriteTW8842(client, 0x65, (wTemp & 0x00FF));
        bk_pr_debug("meas->valid R664R665=%d\n",wTemp);
        
        wTemp = meas->vStart;
        //WriteTW8842(client, 0xFF, 6);
        ReadTW8842(client, 0x68, &bTemp);
        bTemp &= 0xE0;
        bTemp |= (wTemp >> 8);
        WriteTW8842(client, 0x68, bTemp);
        WriteTW8842(client, 0x69, (wTemp & 0x00FF));
        bk_pr_debug("meas->valid R667R669=%d\n",wTemp);        
    }

    return 0;
}



/**
 * download default DTVB UYVY 2Lane register values
 * or               DTVB UYVY 4Lane, depend on state->tx.lane
 */
static int tw8842_init_chip_registers(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;

    pr_debug("download tw8842 default regs.");

    if(state->is_dummy) {
        return 0;
    }
            
    WriteTW8842S(client, tw8842_regs_default, ARRAY_SIZE(tw8842_regs_default));

    WriteTW8842(client, 0xff, 6);
    WriteTW8842(client, 0x60, 0x04);    /* DTVB */    
    if(state->tx.lane == 4) {
        bk_pr_debug("default: DTVB_YUV16_720P_YUV 4Lane.");
        WriteTW8842S(client, tw8842_regs_720P_MIPI_YUV4,
                   ARRAY_SIZE(tw8842_regs_720P_MIPI_YUV4));
    }
    else {
        bk_pr_debug("default: DTVB_YUV16_720P_YUV 2Lane.");
        WriteTW8842S(client, tw8842_regs_720P_MIPI_YUV2,
                   ARRAY_SIZE(tw8842_regs_720P_MIPI_YUV2));
    }
    if(state->tx.vc_ch) {               
        tw8842_mipi_set_virtual_channel(state, state->tx.vc_ch);
    }
    if(state->tx.continous_clock) {
        tw8842_mipi_set_continous_clock(state, state->tx.continous_clock);
    }
    
    tw8842_reset(state);   

    return 0;
}

//===========================================================================

/*
    480I input
    RB5[2]=0 Off AVC_EN
    R08[7:6]=01b 1x output clock
    R08[5:4]=00b 1x input clock                     1440x240
        hPeriod 1716    hDE:1440 HS:124    
        vTotal:263(262) vDE:240 v-bp:18 vfp:4
        Interlaced=1

    480I input
    RB5[2]=0 Off AVC_EN
    R08[7:6]=01b 2x output clock
    R08[5:4]=00b 1x input clock                     720x240
        hPeriod 1716    hDE:1440 HS:124    
        vTotal:263(262) vDE:240 v-bp:18 vfp:4
        Interlaced=1


    RB5[2]=0 Off AVC_EN
    R08[7:6]=01b 1x output clock
    R08[5:4]=01b 2x input clock
        hPeriod 858    hDE:720 HS:62                1440x240
        vTotal:263(262) vDE:240 v-bp:18 vfp:4
        Interlaced=1

    RB5[2]=1 OFF AVC_EN     
    -> R08[7:6]=01b 2x output clock
    -> R08[5:4]=01b 2x input clock
        hPeriod 858    hDE:720 HS:62                720x240
        vTotal:263(262) vDE:240 v-bp:18 vfp:4
        Interlaced=1


    RB5[2]=1 ON AVC_EN     
    -> R08[7:6]=01b 2x output clock
    -> R08[5:4]=01b 2x input clock
        hPeriod 858    hDE:720 HS:62                720x240
        vTotal:263(262) vDE:240 v-bp:18 vfp:4
        Interlaced=1
        
*/
#define SIL9135_CHIP_ID0     0x91
#define SIL9135_CHIP_ID1     0x35

struct tw8842_i2c_client {
    char name[16];
    unsigned short i2cid;
    unsigned short reg_bits;
    unsigned short val_bits;
    unsigned short locked;
};
static const struct tw8842_i2c_client tw8842_ext_clients[] = {
    {
        .name = "hdmi1 video",
        .i2cid       =0x30, /*0x60*/
        .reg_bits    =8,
        .val_bits    =8,
    },
    {
        .name = "hdmi1 packet",
        .i2cid       =0x34, /*0x68*/
        .reg_bits    =8,
        .val_bits    =8,
    },
    {
        .name = "hdmi2 video",
        .i2cid       =0x31, /*0x62*/
        .reg_bits    =8,
        .val_bits    =8,
    },
    {
        .name = "hdmi2 packet",
        .i2cid       =0x35, /*0x6A*/
        .reg_bits    =8,
        .val_bits    =8,
    },
    {
        .name = "tc358748",
        .i2cid       =0x0e, /*0x1C*/
        .reg_bits    =16,
        .val_bits    =8,
    }
};
#define TW8842_CLIENT_MAX   5
static const struct i2c_board_info i2c_info[]={
    {
        .type = "hdmi1_video",
        .addr = 0x30, /*0x60*/
    },
    {
        .type = "hdmi1_packet",
        .addr = 0x34, /*0x68*/
    },
    {
        .type = "hdmi2_video",
        .addr = 0x31, /*0x62*/
    },
    {
        .type = "hdmi2_packet",
        .addr = 0x35, /*0x6A*/
    },
    {
        .type = "tc358748",
        .addr = 0x0e, /*0x1C*/
    }
};


static int tw8842_initialise_clients(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    int i;
    u8 tmp0,tmp1;
    u16 wTemp;
    int ret;
    
    for(i = 0; i < TW8842_CLIENT_MAX; i++) {
        bk_pr_debug("On tw8842_initialise_clients 0x%x(%x)",
            i2c_info[i].addr, i2c_info[i].addr << 1);
        state->i2c_clients[i] =
            i2c_new_dummy_device(client->adapter, i2c_info[i].addr);

        if (state->i2c_clients[i] == NULL) {
            pr_err("Err failed to create i2c client %s:%x\n", 
                tw8842_ext_clients[i].name,
                tw8842_ext_clients[i].i2cid);
            continue;
        }
    }

    if(state->is_dummy)
        return 0;

    /* SIL9135 hdmi1_video on DC_A */
    if(state->i2c_clients[0] != NULL) {
        ret=ReadTW8842_smbus(state->i2c_clients[0], 0x03, &tmp0);
        if(ret==0) {
            ret=ReadTW8842_smbus(state->i2c_clients[0], 0x02, &tmp1);
        }            
        if(ret) {
            bk_pr_err("Err DC_A SIL9135 smbus:0x%02x",
                i2c_info[0].addr);
        }
        else {
            pr_info("DC_A SIL9135 smbus:0x%02x Read %02X%02X", 
                (unsigned int)i2c_info[0].addr, tmp0,tmp1);
            if(tmp0 != SIL9135_CHIP_ID0 || tmp1 != SIL9135_CHIP_ID1)
                pr_info(" -->Fail\n");            
            else {
                state->dc_a = state->i2c_clients[0];
                state->dc_a_packet = state->i2c_clients[1];
            }
            /* See Errta #HW2. 
               TC3587 need REFCLK that comes from SIL9136. 
               So, Download SIL9135 register first, and then check TC3587 ID.
            */
            tw8842_init_sil9135(state, DAUGHTER_CARD_A, SIL9135_MODE_YUV16);
        }
                    
    }
    /* SIL9135 hdmi2_video on DC_B */
    if(state->i2c_clients[2] != NULL) {
        ret=ReadTW8842_smbus(state->i2c_clients[2], 0x03, &tmp0);
        if(ret==0) {
            ret=ReadTW8842_smbus(state->i2c_clients[2], 0x02, &tmp1);
        }            
        if(ret) {
            bk_pr_err("Err DC_B SIL9135 smbus:0x%02x",
                i2c_info[2].addr);
        }
        else {
            pr_info("DC_B SIL9135 smbus:0x%02x Read %02X%02X", 
                (unsigned int)i2c_info[2].addr, tmp0,tmp1);
            if(tmp0 != SIL9135_CHIP_ID0 || tmp1 != SIL9135_CHIP_ID1)
                pr_info(" -->Fail\n");            
            else {
                state->dc_b = state->i2c_clients[2];
                state->dc_b_packet = state->i2c_clients[3];
            }
            tw8842_init_sil9135(state, DAUGHTER_CARD_B, SIL9135_MODE_YUV16);
            
        }            
    }
    /* tc358748 on DC_A */
    if(state->i2c_clients[4] != NULL) {
        ret=ReadTW8842_22(state->i2c_clients[4], 0x0000, &wTemp);
        if(ret) {
        	/* If customer use "AUTO" on J8, it reports an error. 
        	   If use 3.3V with REFCLK, we can read TC358748 ID */
            bk_pr_err("Err DC_A TC358748 smbus:0x%02x",
                i2c_info[4].addr);
        }
        else {
            if(wTemp != 0x4401)
                bk_pr_err("DC_A TC358748 invalid ID 0x%X", wTemp); 
            else {                
                pr_info("DC_A TC358748 ID:0x%02x Read 4401", 
                    (unsigned int)i2c_info[2].addr);
                state->dc_a_tc = state->i2c_clients[4];                    
            }
            //To Errta #HW2, download DC_A_TC also.
            WriteTW8842S_Multi(state->dc_a_tc, 
                DTVA_TC3587_720P60_16TO_2Lane,
                ARRAY_SIZE(DTVA_TC3587_720P60_16TO_2Lane));
        }
    }
    return 0;
}

static void tw8842_unregister_clients(struct tw8842_state *state)
{
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(state->i2c_clients); i++) {
        if (state->i2c_clients[i])
            i2c_unregister_device(state->i2c_clients[i]);
    }
}


//=============================================================================
/* -----------------------------------------------------------------------------
 * Media Operations
 */

static const struct media_entity_operations tw8842_media_ops = {
    .link_validate = v4l2_subdev_link_validate,
};

/* -----------------------------------------------------------------------------
 * HW setup
 */

static int tw8842_check_chip_id(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 id, rev;

    if(state->is_dummy) {
        pr_info("Renesas tw8842 dummy driver\n");
        return 0;
    }
    WriteTW8842(client, 0xFF, 0);
    ReadTW8842(client, 0x00, &id);
    if (id != TW8842_CHIP_ID) {
        bk_pr_warning("tw8842 is not found, chip id reg 0x00 = 0x%x.\n", id);
        /* dummy mode */
        pr_err(" ***enable dummy to debug***\n");
        state->is_dummy=1;
        return 0; /* or -ENODEV */
    }

    ReadTW8842(client, 0x01, &rev);
    pr_info("Renesas tw8842 id:%2X rev:%2X is found.\n",id, rev);     

    return 0;
}


/* -----------------------------------------------------------------------------
 * i2c driver
 */

void tw8842_subdev_init(struct v4l2_subdev *sd, struct tw8842_state *state,
             const struct v4l2_subdev_ops *ops, u32 function,
             const char *ident)
{
    v4l2_subdev_init(sd, ops);
    sd->flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;

    /* the owner is the same as the i2c_client's driver owner */
    sd->owner = state->dev->driver->owner;
    sd->dev = state->dev;

    v4l2_set_subdevdata(sd, state);

    /* initialize name */
    snprintf(sd->name, sizeof(sd->name), "%s %d-%04x %s",
        state->dev->driver->name,
        i2c_adapter_id(state->client->adapter),
        state->client->addr, ident);

    sd->entity.function = function;
    sd->entity.ops = &tw8842_media_ops;
}

/**
 * parse device tree
 */
static int tw8842_parse_dt(struct tw8842_state *state)
{
    struct device_node *ep_np = NULL;
    struct of_endpoint ep;
    bool found = false;
    struct v4l2_fwnode_endpoint v4l2_ep;
    struct i2c_client *client = state->client;

    pr_debug("On tw8842_parse_dt\n");

    for_each_endpoint_of_node(state->dev->of_node, ep_np) {
        of_graph_parse_endpoint(ep_np, &ep);

        v4l2_ep.bus_type = V4L2_MBUS_CSI2_DPHY; 
        v4l2_fwnode_endpoint_parse(of_fwnode_handle(ep_np), &v4l2_ep);

        //---v4l_info(client, "Endpoint %s on port %d",
        //---        of_node_full_name(ep.local_node),
        //---        ep.port);

        if (ep.port >= TW8842_PORT_MAX ) {
            v4l_err(client, "Invalid endpoint %s on port %d",
                of_node_full_name(ep.local_node),
                ep.port);
            continue;
        }

        if (state->endpoints[ep.port]) {
            v4l_err(client,
                "Multiple port endpoints are not supported");
            continue;
        }

        of_node_get(ep_np);
        state->endpoints[ep.port] = ep_np;

        if (ep.port == TW8842_PORT_CSI2) {
            state->tx.lane = v4l2_ep.bus.mipi_csi2.num_data_lanes;
            
            /* BKNote
                v4l2_ep.bus.mipi_csi2.flag has flags value on the "struct v4l2_mbus_config"
                so, it can assign lane, vc, and clock_mode.
                But, I can not find out the example.
            */
            
            if (of_property_read_u32(ep_np, "virtual-channel", &state->tx.vc_ch))
                state->tx.vc_ch = 0;
            
            if (state->tx.vc_ch > 3) {
                bk_pr_debug("%s read virtual-channel=%d. Too big\n", __func__, state->tx.vc_ch);
                state->tx.vc_ch = 0;
            }

            if (of_property_read_u32(ep_np, "continous-clock", &state->tx.continous_clock))
                state->tx.continous_clock = 0;
                        
            bk_pr_err("%s vc:%d lane:%d cclock:%d\n",__func__, 
                state->tx.vc_ch, state->tx.lane, state->tx.continous_clock);
        }
        found = true;
    }
    return found ? 0 : -ENODEV;
}


static void tw8842_dt_cleanup(struct tw8842_state *state)
{
    unsigned int i;

    for (i = 0; i < TW8842_PORT_MAX; i++)
        of_node_put(state->endpoints[i]);
}


/**
 * Probe TW8842
 */

static int tw8842_probe(struct i2c_client *client,
            const struct i2c_device_id *id)
{
    struct tw8842_state *state;
    int ret;

    printk(KERN_ERR "In tw8842_probe\n");

    /* Check if the adapter supports the needed features */
    if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
        pr_info("**Renesas tw8842_probe failed**");
        return -EIO;
    }
 
    state = kzalloc(sizeof(struct tw8842_state), GFP_KERNEL);
    if (state == NULL)
        return -ENOMEM;

    mutex_init(&state->mutex);

    state->dev = &client->dev;
    state->client = client;    
    state->is_dummy = 0;
    state->mipi_power = 0; /* R670[7] was 1. mipi_power_down */

    i2c_set_clientdata(client, state);

    /* read device tree & link_config data to ..*/
    ret = tw8842_parse_dt(state);
    if (ret) {
        dev_err(&client->dev, "tw8842 parse error\n");
        goto err_free_mutex;
    }

    v4l_info(client, "chip find @ 0x%02x (%s)\n",
        client->addr << 1, client->adapter->name);

    ret = tw8842_check_chip_id(state);
    if (ret) {
        dev_err(&client->dev, "tw8842 check chip id failed\n");
        goto err_cleanup_dt;
    }

    ret=tw8842_init_chip_registers(state); 
    if (ret) {
        pr_err("Failed to init chip registers\n");
        goto err_cleanup_dt;
    }
    ret = tw8842_initialise_clients(state);
    if (ret) {
        pr_err("Failed to setup client\n");
        goto err_cleanup_clients;
    }
    ret = tw8842_afe_init(&state->afe);
    if (ret) {
        pr_err("Failed to probe AFE\n");
        goto err_cleanup_clients;
    }
    ret = tw8842_dtva_init(state, &state->dtva);
    if (ret) {
        pr_err("Failed to probe DTVA\n");
        goto err_cleanup_mipirx;
    }
    ret = tw8842_mipirx_init(state, &state->mipirx);
    if (ret) {
        pr_err("Failed to probe MIPIRX\n");
        goto err_cleanup_afe;
    }    
    
    ret = tw8842_dtvb_init(state, &state->dtvb);
    if (ret) {
        pr_err("Failed to probe DTVB\n");
        goto err_cleanup_dtva;
    }
    ret = tw8842_lvdsrx1_init(state, &state->lvdsrx1);
    if (ret) {
        pr_err("Failed to probe LVDSRX1\n");
        goto err_cleanup_dtvb;
    }
    ret = tw8842_lvdsrx2_init(state, &state->lvdsrx2);
    if (ret) {
        pr_err("Failed to probe LVDSRX2\n");
        goto err_cleanup_lvdsrx1;
    }

    ret = tw8842_csi2_init(state, &state->tx);
    if (ret) {
        pr_err("Failed to probe TX\n");
        goto err_cleanup_lvdsrx2;
    }

#ifdef BKTODO_ADD_EXT_DEVICE
    ret = tw8842_hdmi1_init(&state->lvdsrx1);
    if (ret) {
        pr_err("Failed to probe HDMI1\n");
        goto err_cleanup_csi2;
    }
    ret = tw8842_tc3587_init(&state->lvdsrx1);
    if (ret) {
        pr_err("Failed to probe TC3587\n");
        goto err_cleanup_hdmi1;
    }
    ret = tw8842_hdmi2_init(&state->hdmi2);
    if (ret) {
        pr_err("Failed to probe HDMI2\n");
        goto err_cleanup_tc3587;
    }
#endif
    pr_err("Finish tw8842_probe\n");

    return 0;
    
#ifdef BKTODO_ADD_EXT_DEVICE
err_cleanup_hdmi2:
    tw8842_hdmi2_cleanup(&state->hdmi2);
err_cleanup_tc3587:
    tw8842_tc3587_cleanup(&state->tc3587);
err_cleanup_hdmi1:
    tw8842_hdmi1_cleanup(&state->hdmi1);
err_cleanup_csi2:
    tw8842_csi2_cleanup(&state->csi2tx);
#endif
err_cleanup_lvdsrx2:
    tw8842_lvdsrx2_cleanup(&state->lvdsrx2);
err_cleanup_lvdsrx1:
    tw8842_lvdsrx1_cleanup(&state->lvdsrx1);
err_cleanup_dtvb:
    tw8842_dtvb_cleanup(&state->dtvb);
err_cleanup_dtva:
    tw8842_dtva_cleanup(&state->dtva);
err_cleanup_mipirx:
    tw8842_mipirx_cleanup(&state->mipirx);
err_cleanup_afe:
    tw8842_afe_cleanup(&state->afe);
err_cleanup_clients:
    tw8842_unregister_clients(state);
err_cleanup_dt:
    tw8842_dt_cleanup(state);
err_free_mutex:
    mutex_destroy(&state->mutex);
    kfree(state);

    return ret;
}

static int tw8842_remove(struct i2c_client *client)
{
    struct tw8842_state *state = i2c_get_clientdata(client);

    tw8842_afe_cleanup(&state->afe);
    tw8842_mipirx_cleanup(&state->mipirx);
    tw8842_dtva_cleanup(&state->dtva);
    tw8842_dtvb_cleanup(&state->dtvb);
    tw8842_lvdsrx1_cleanup(&state->lvdsrx1);
    tw8842_lvdsrx2_cleanup(&state->lvdsrx2);
    tw8842_csi2_cleanup(&state->tx);
    tw8842_unregister_clients(state);
    tw8842_dt_cleanup(state);
    mutex_destroy(&state->mutex);

    kfree(state);

    return 0;
}

#ifdef CONFIG_PM_SLEEP
static int tw8842_suspend(struct device *dev)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct tw8842_state *state = i2c_get_clientdata(client);

    if(state->is_dummy) {
        return 0;
    }

    tw8842_mipi_power(state, 0);

    return 0;
}

static int tw8842_resume(struct device *dev)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct tw8842_state *state = i2c_get_clientdata(client);

    if(state->is_dummy) {
        return 0;
    }

    tw8842_mipi_power(state, 1);
    tw8842_reset(state);

    return 0;
}

static const struct dev_pm_ops tw8842_pm_ops = {
    SET_LATE_SYSTEM_SLEEP_PM_OPS(tw8842_suspend, tw8842_resume)
};
#endif

static const struct i2c_device_id tw8842_id[] = {
    { "tw8842", 0 },
    { },
};
MODULE_DEVICE_TABLE(i2c, tw8842_id);

static const struct of_device_id tw8842_of_table[] = {
    { .compatible = "tw,tw8842", },
    { }
};
MODULE_DEVICE_TABLE(of, tw8842_of_table);

static struct i2c_driver tw8842_driver = {
    .driver = {
        .name = "tw8842",
#ifdef CONFIG_PM_SLEEP
        .pm = &tw8842_pm_ops,
#endif
        .of_match_table = tw8842_of_table,
    },
    .probe = tw8842_probe,
    .remove = tw8842_remove,
    .id_table = tw8842_id,
};

module_i2c_driver(tw8842_driver);

MODULE_AUTHOR("Brian Kang <brian.kang.ry@renesas.com>");
MODULE_DESCRIPTION("TW8842 video receiver");
MODULE_LICENSE("GPL v2");



