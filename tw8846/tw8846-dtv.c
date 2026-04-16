/*
 * Driver for Renesas TW8846 Digital receiver
 *
 * Copyright (C) 2018 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 */

#include <linux/delay.h>
#include <linux/module.h>
#include <linux/mutex.h>

#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-dv-timings.h>
#include <media/v4l2-ioctl.h>

#include <uapi/linux/v4l2-dv-timings.h>

#include "tw8846.h"

#ifdef CONFIG_BK_PR_ERR_MESSAGE
    #define    bk_pr_err(fmt,args...) pr_err(fmt,##args)
#else
    #define    bk_pr_err(fmt,args...)
#endif

/* -----------------------------------------------------------------------------
 * Internal 
 */
#define TW8846_MEASURE_SRC_DEC        0
#define TW8846_MEASURE_SRC_DTVA1    2
#define TW8846_MEASURE_SRC_DTVA2    3
#define TW8846_MEASURE_SRC_DTVB1    4
#define TW8846_MEASURE_SRC_DTVB2    5
#define TW8846_MEASURE_SRC_LVDSRX1    6
#define TW8846_MEASURE_SRC_LVDSRX2    7

int tw8846_measure_init(struct tw8846_state *state, int input)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

    if(state->is_dummy)
        return 0;
    
    WriteTW88(client, 0xFF, 0x05);
    /* select measure source : for example TW8846_MEASURE_SRC_DTVA1 */    
    bTemp = ReadTW88(client, 0x08);
    bTemp &= ~0xF0;
    bTemp |= (input << 4);
    WriteTW88(client, 0x08, bTemp);
    
    /* select 27MHz for vFreq */
    bTemp = ReadTW88(client, 0x09);
    WriteTW88(client, 0x09, bTemp | 0x80);
        
    return 0;   
}


int tw8846_measure_start_wait(struct tw8846_state *state,int max_wait)
{
    struct i2c_client *client = state->client;
    volatile u8 bTemp;
    int loop = max_wait;

    if(state->is_dummy)
        return 0;
    
    WriteTW88(client, 0xFF, 0x05);
    WriteTW88(client, 0x08, ReadTW88(client, 0x08) | 0x01);    

    while(loop) {
        bTemp = ReadTW88(client, 0x08);
        if((bTemp & 0x01)==0)
            break;
        
        msleep(10);
        loop--;
    }          
    if(loop==0)
        return -1;  
    
    return 0;
}



/* -----------------------------------------------------------------------------
 * DTV 
 */

#define TW8846_DTV_MIN_WIDTH        640
#define TW8846_DTV_MIN_HEIGHT        480
#define TW8846_DTV_MAX_WIDTH        1920
#define TW8846_DTV_MAX_HEIGHT        1200

/* V4L2_DV_BT_CEA_720X480I59_94 - 0.5 MHz */
#define TW8846_DTV_MIN_PIXELCLOCK    13000000
/* V4L2_DV_BT_DMT_1600X1200P60 */
#define TW8846_DTV_MAX_PIXELCLOCK    162000000

static const struct v4l2_dv_timings_cap tw8846_dtv_timings_cap = {
    .type = V4L2_DV_BT_656_1120,
    /* keep this initialization for compatibility with GCC < 4.4.6 */
    .reserved = { 0 },

    V4L2_INIT_BT_TIMINGS(TW8846_DTV_MIN_WIDTH, TW8846_DTV_MAX_WIDTH,
                 TW8846_DTV_MIN_HEIGHT, TW8846_DTV_MAX_HEIGHT,
                 TW8846_DTV_MIN_PIXELCLOCK,
                 TW8846_DTV_MAX_PIXELCLOCK,
                 V4L2_DV_BT_STD_CEA861 | V4L2_DV_BT_STD_DMT,
                 V4L2_DV_BT_CAP_PROGRESSIVE)
};

struct tw8846_dtv_video_standards {
    struct v4l2_dv_timings timings;
    u8 vid_std;
    u8 v_freq;
};

static const struct tw8846_dtv_video_standards
tw8846_dtv_video_standards[] = {
    { V4L2_DV_BT_CEA_720X480P59_94, 0x4a, 0x00 },
    { V4L2_DV_BT_CEA_720X576P50,     0x4b, 0x00 },
    { V4L2_DV_BT_CEA_1280X720P60,     0x53, 0x00 },
    { V4L2_DV_BT_CEA_1280X720P50,     0x53, 0x01 },
    { V4L2_DV_BT_CEA_1280X720P30,     0x53, 0x02 },
    { V4L2_DV_BT_CEA_1280X720P25,     0x53, 0x03 },
    { V4L2_DV_BT_CEA_1280X720P24,     0x53, 0x04 },
    { V4L2_DV_BT_CEA_1920X1080P60,     0x5e, 0x00 },
    { V4L2_DV_BT_CEA_1920X1080P50,     0x5e, 0x01 },
    { V4L2_DV_BT_CEA_1920X1080P30,     0x5e, 0x02 },
    { V4L2_DV_BT_CEA_1920X1080P25,     0x5e, 0x03 },
    { V4L2_DV_BT_CEA_1920X1080P24,     0x5e, 0x04 },
    /* SVGA */
    { V4L2_DV_BT_DMT_800X600P56,     0x80, 0x00 },
    { V4L2_DV_BT_DMT_800X600P60,     0x81, 0x00 },
    { V4L2_DV_BT_DMT_800X600P72,     0x82, 0x00 },
    { V4L2_DV_BT_DMT_800X600P75,     0x83, 0x00 },
    { V4L2_DV_BT_DMT_800X600P85,     0x84, 0x00 },
    /* SXGA */
    { V4L2_DV_BT_DMT_1280X1024P60,     0x85, 0x00 },
    { V4L2_DV_BT_DMT_1280X1024P75,     0x86, 0x00 },
    /* VGA */
    { V4L2_DV_BT_DMT_640X480P60,     0x88, 0x00 },
    { V4L2_DV_BT_DMT_640X480P72,     0x89, 0x00 },
    { V4L2_DV_BT_DMT_640X480P75,     0x8a, 0x00 },
    { V4L2_DV_BT_DMT_640X480P85,     0x8b, 0x00 },
    /* XGA */
    { V4L2_DV_BT_DMT_1024X768P60,     0x8c, 0x00 },
    { V4L2_DV_BT_DMT_1024X768P70,     0x8d, 0x00 },
    { V4L2_DV_BT_DMT_1024X768P75,     0x8e, 0x00 },
    { V4L2_DV_BT_DMT_1024X768P85,     0x8f, 0x00 },
    /* UXGA */
    { V4L2_DV_BT_DMT_1600X1200P60,     0x96, 0x00 },
};

static void tw8846_fill_optional_dv_timings(struct v4l2_dv_timings *timings)
{
    v4l2_find_dv_timings_cap(timings, &tw8846_dtv_timings_cap,
                 250000, NULL, NULL);
}

static bool tw8846_dtv_has_signal(struct tw8846_state *state)
{
    if(state->is_dummy)
        return 0;

    return tw8846_measure_start_wait(state,100); 
}

static int tw8846_dtv_set_video_timings(struct tw8846_state *state,
                      const struct v4l2_dv_timings *timings)
{
    const struct tw8846_dtv_video_standards *stds =
        tw8846_dtv_video_standards;
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(tw8846_dtv_video_standards); i++) {
        if (!v4l2_match_dv_timings(timings, &stds[i].timings, 250000,
                       false))
            continue;
    }

    if (i >= ARRAY_SIZE(tw8846_dtv_video_standards))
        return -EINVAL;

    return 0;
}

/* -----------------------------------------------------------------------------
 * v4l2_subdev_core_ops
 */
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
static int tw8846_core_dtv_g_register(struct v4l2_subdev *sd, struct v4l2_dbg_register *reg)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    struct i2c_client *client = state->client;

    if(state->is_dummy) {
        reg->val =0xBF;
        return 0;
    }

    if(reg->match.addr != TW8846_I2C_IO)
        return -EINVAL;

    reg->val = (u8)ReadTW88(client, (u8)reg->reg) & 0x00FF;
    return 0;        
}
static int tw8846_core_dtv_s_register(struct v4l2_subdev *sd, const struct v4l2_dbg_register *reg)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    struct i2c_client *client = state->client;

    if(state->is_dummy)
        return 0;

    if(reg->match.addr != TW8846_I2C_IO)
        return -EINVAL;

    WriteTW88(client, (u8)reg->reg, (u8)reg->val);
    return 0;

}
#endif

static const struct v4l2_subdev_core_ops tw8846_core_ops_dtv = {
//    int (*log_status)(struct v4l2_subdev *sd);
//    int (*s_io_pin_config)(struct v4l2_subdev *sd, size_t n,
//                      struct v4l2_subdev_io_pin_config *pincfg);
//    int (*init)(struct v4l2_subdev *sd, u32 val);
//    int (*load_fw)(struct v4l2_subdev *sd);
//    int (*reset)(struct v4l2_subdev *sd, u32 val);
//    int (*s_gpio)(struct v4l2_subdev *sd, u32 val);
//    long (*ioctl)(struct v4l2_subdev *sd, unsigned int cmd, void *arg);
#ifdef CONFIG_COMPAT
//    long (*compat_ioctl32)(struct v4l2_subdev *sd, unsigned int cmd,
//                   unsigned long arg);
#endif
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
    .g_register = tw8846_core_dtv_g_register,
    .s_register = tw8846_core_dtv_s_register,
#endif
//    int (*s_power)(struct v4l2_subdev *sd, int on);
//    int (*interrupt_service_routine)(struct v4l2_subdev *sd,
//                        u32 status, bool *handled);
//    int (*subscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//                   struct v4l2_event_subscription *sub);
//    int (*unsubscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//                 struct v4l2_event_subscription *sub);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 */

static int tw8846_dtv_s_dv_timings(struct v4l2_subdev *sd,
                     struct v4l2_dv_timings *timings)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    int ret;

    if (!timings)
        return -EINVAL;

    if (v4l2_match_dv_timings(&dtv->timings, timings, 0, false))
        return 0;

    if (!v4l2_valid_dv_timings(timings, &tw8846_dtv_timings_cap,
                   NULL, NULL))
        return -ERANGE;

    tw8846_fill_optional_dv_timings(timings);

    mutex_lock(&state->mutex);

    ret = tw8846_dtv_set_video_timings(state, timings);
    if (ret)
        goto error;

    dtv->timings = *timings;

    mutex_unlock(&state->mutex);

    return 0;

error:
    mutex_unlock(&state->mutex);
    return ret;
}

static int tw8846_dtv_g_dv_timings(struct v4l2_subdev *sd,
                     struct v4l2_dv_timings *timings)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);

    mutex_lock(&state->mutex);

    *timings = dtv->timings;

    mutex_unlock(&state->mutex);

    return 0;
}

#define MEAS1_REG_VPERIOD_522       0x22
#define MEAS1_REG_HRISE2FALL_526    0x26
#define MEAS1_REG_HRISE2ACTEND_528  0x28
#define MEAS1_REG_VPLUSE_W_52A      0x2A
#define MEAS1_REG_VRISE_PCNT_52C    0x2C
#define MEAS1_REG_HSTART_530        0x30
#define MEAS1_REG_HEND_534          0x34
#define MEAS1_REG_VSTART_538        0x38
#define MEAS1_REG_VEND_53C          0x3C
#define MEAS1_REG_VPERIOD_27M_545   0x45       

static int tw8846_dtv_query_dv_timings(struct v4l2_subdev *sd,
                     struct v4l2_dv_timings *timings)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    struct i2c_client *client = state->client;
    struct v4l2_bt_timings *bt = &timings->bt;
    u16 wStart;
    u16 Rise2Fall;
    u16 hPeriod, vPeriod;
    u32 dTemp;
    u16 wTemp;
    u32 vFreq;
    int ret;
    int interlaced;

    pr_debug("In %s\n", __func__);

    if (!timings)
        return -EINVAL;

    if(state->is_dummy) { /* BK180618 */
        ret = tw8846_dtv_fill_dv_timings(sd, timings);
        return ret;
    }

    memset(timings, 0, sizeof(struct v4l2_dv_timings));

    if (tw8846_dtv_has_signal(state)) {
        pr_err("%s No Signal\n", __func__);
        return -ENOLINK;
    }

    timings->type = V4L2_DV_BT_656_1120;
    dtv->double_clocked = 0;
    WriteTW88(client, 0xFF, 0x05);

    /* vertical */
    ReadTW88WordInc(client, vPeriod, MEAS1_REG_VPERIOD_522);    
    ReadTW88WordInc(client, wStart, MEAS1_REG_VSTART_538);
    ReadTW88WordInc(client, wTemp, MEAS1_REG_VEND_53C);       
    bt->height = wTemp - wStart + 1;  
    ReadTW88WordInc(client, Rise2Fall, MEAS1_REG_VPLUSE_W_52A); 

    if(Rise2Fall > bt->height) {
        bt->vbackporch = wStart;
        bt->vsync = vPeriod - Rise2Fall ;
    }        
    else {
        bt->polarities |= V4L2_DV_VSYNC_POS_POL;
        bt->vbackporch = wStart - Rise2Fall;
        bt->vsync = Rise2Fall;
    }            
    bt->vfrontporch = vPeriod - bt->height - bt->vsync - bt->vbackporch;


    /* horizontal */
    ReadTW88WordInc(client, wStart, MEAS1_REG_HSTART_530);
    ReadTW88WordInc(client, wTemp, MEAS1_REG_HEND_534);
    bt->width = wTemp - wStart + 1;    
    ReadTW88WordInc(client, Rise2Fall, MEAS1_REG_HRISE2FALL_526);

    if(Rise2Fall  > bt->width) {
        bt->hbackporch = wStart;        
        bt->hfrontporch = Rise2Fall;

        ReadTW88WordInc(client, wTemp, MEAS1_REG_HRISE2ACTEND_528);
        bt->hfrontporch -= wTemp;
                
        /* get hsync on active_low */
        WriteTW88(client, 0x0A, ReadTW88(client, 0x0A) | 0x20); 
        ret=tw8846_measure_start_wait(state, 34);
        //if(ret) {
        //    pr_err("%s fail measure_wait(34)\n",__func__);
        //}
        
        ReadTW88WordInc(client, Rise2Fall, MEAS1_REG_HRISE2FALL_526);
        bt->hsync = Rise2Fall;
           
        WriteTW88(client, 0x0A, ReadTW88(client, 0x0A) & ~0x20);
        ret=tw8846_measure_start_wait(state, 34);
        //if(ret) {
        //    pr_err("%s fail measure_wait(34)\n",__func__);
        //}
        hPeriod = bt->width + bt->hfrontporch + bt->hsync + bt->hbackporch;
    }
    else {
        bt->polarities |= V4L2_DV_HSYNC_POS_POL;
        bt->hbackporch = wStart - Rise2Fall;
        bt->hsync = Rise2Fall;
        ReadTW88WordInc(client, hPeriod, MEAS1_REG_VRISE_PCNT_52C);
        bt->hfrontporch = hPeriod - bt->width - bt->hsync - bt->hbackporch;         
    }
    
    /* vFreq */
    dTemp = ReadTW88(client, MEAS1_REG_VPERIOD_27M_545);    dTemp <<= 8;
    dTemp |= ReadTW88(client, MEAS1_REG_VPERIOD_27M_545+1);   dTemp <<= 8;
    dTemp |= ReadTW88(client, MEAS1_REG_VPERIOD_27M_545+2);
    
    vFreq = 27000000;
    vFreq *= 100; /* no float */
    vFreq /= dTemp; 
    if(vFreq == 5993)
        vFreq += 1;

    interlaced = 0;            
    if(bt->width==720 || bt->width==1440)
        if(bt->height==240 || bt->height==288)
            interlaced = 1;
    if(bt->width==1920 && bt->height==540) 
        interlaced = 1; 

    if(interlaced && (hPeriod < bt->width)) {
        hPeriod *= 2;
        bt->hfrontporch = hPeriod - bt->width - bt->hsync - bt->hbackporch;
    }

    if(interlaced) {
        bt->interlaced = V4L2_DV_INTERLACED;
        if(vPeriod % 2) {
            /* we read Odd Field */
            vPeriod--;
            vPeriod *=2;
            vPeriod +=1;
            bt->height *=2;

            bt->il_vfrontporch = bt->vfrontporch;
            bt->il_vsync = bt->vsync;
            bt->il_vbackporch = bt->vbackporch;

            bt->vbackporch--;
        }
        else {
            /* we read Even Field */
            vPeriod *=2;
            vPeriod +=1;
            bt->height *=2;

            bt->il_vfrontporch = bt->vfrontporch;
            bt->il_vsync = bt->vsync;
            bt->il_vbackporch = bt->vbackporch +1;
        }

        if(bt->width==1440) { 
            dtv->double_clocked = 1;

            bt->width /= 2;
            if(bt->hfrontporch %2) {
                bt->hfrontporch /= 2;
                bt->hfrontporch++;
            }
            else {
                bt->hfrontporch /= 2;
            }
            bt->hsync /= 2;
            bt->hbackporch /= 2;
            hPeriod /=2;
        }
        /* convert P to I, for example. 60Hz to 30Hz */
        vFreq /= 2;
    }

    dTemp = hPeriod;
    dTemp *= vPeriod;
    dTemp /= 10;
    dTemp *= vFreq; 
    dTemp /= 10;
    bt->pixelclock = dTemp;  
    // BKFYI If you want to convert as 60, use below 
    //  vFreq += 100;
    //  vFreq /= 100;                
    bk_pr_err("%s %dx%d%s(%dx%d) %lldHz %d.%02dfps %s\n", 
        "query_dv_timings", //__func__, 
        bt->width, bt->height,
        bt->interlaced ? "I":"P",
        hPeriod,vPeriod,
        bt->pixelclock,
        vFreq /100,  vFreq %100,
    dtv->double_clocked ? "double_clocked":" ");


    tw8846_fill_optional_dv_timings(timings);

    /*
     * No interrupt handling is implemented yet.
     * There should be an IRQ when a cable is plugged and the new timings
     * should be figured out and stored to state.
     */
    dtv->timings = *timings;

    return 0;
}


static int tw8846_dtv_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);

    mutex_lock(&state->mutex);

    *status = tw8846_dtv_has_signal(state) ? V4L2_IN_ST_NO_SIGNAL : 0;

    mutex_unlock(&state->mutex);

    return 0;
}

static int tw8846_dtv_s_stream(struct v4l2_subdev *sd, int enable)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    int ret;

    bk_pr_err("%s enable:%d\n", __func__, enable);

    mutex_lock(&state->mutex);

    dtv->streaming = enable;

#if 1 //BK180529. Co-work with a patch on rcar_csi2_s_stream()
    ret=tw8846_mipi_power(state, enable);
    if(enable) {
        ret = tw8846_mipi_check_MipiOn(state);
        if(ret==0) {
            pr_err("ERROR on %s MIPI_ON failed\n",__func__);
            ret = -1;
        }
        else {
            //pr_debug("TEST on %s MIPI_ON loop:%d\n",__func__,ret-1);
            ret = 0;
        }
    }
#else
    tw8846_mipi_power_offon(state);
    ret = tw8846_mipi_check_MipiOn(state);
    if(ret==0) {
        pr_err("ERROR on %s MIPI_ON failed\n",__func__);
        ret = -1;
    }
    else {
        //pr_debug("TEST on %s MIPI_ON loop:%d\n",__func__,ret-1);
        ret = 0;
    }
#endif

    mutex_unlock(&state->mutex);
    return ret;
}

static int tw8846_dtv_g_pixelaspect(struct v4l2_subdev *sd,
                      struct v4l2_fract *aspect)
{
    aspect->numerator = 1;
    aspect->denominator = 1;

    return 0;
}

static const struct v4l2_subdev_video_ops tw8846_video_ops_dtv = {
//    int (*s_routing)(struct v4l2_subdev *sd, u32 input, u32 output, u32 config);
//    int (*g_routing)(struct v4l2_subdev *sd, u32 *input, u32 *output, u32 *config);
//    int (*s_crystal_freq)(struct v4l2_subdev *sd, u32 freq, u32 flags);
//AFE:    int (*g_std)(struct v4l2_subdev *sd, v4l2_std_id *norm);
//AFE:    int (*s_std)(struct v4l2_subdev *sd, v4l2_std_id norm);
//    int (*s_std_output)(struct v4l2_subdev *sd, v4l2_std_id std);
//    int (*g_std_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
//AFE:    int (*querystd)(struct v4l2_subdev *sd, v4l2_std_id *std);
//AFE:    int (*g_tvnorms)(struct v4l2_subdev *sd, v4l2_std_id *std);
//AFE:    int (*g_tvnorms_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
    .g_input_status = tw8846_dtv_g_input_status,
    .s_stream = tw8846_dtv_s_stream,
    .g_pixelaspect = tw8846_dtv_g_pixelaspect,
//    int (*g_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//    int (*s_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//    int (*g_frame_interval)(struct v4l2_subdev *sd,
//                struct v4l2_subdev_frame_interval *interval);
//    int (*s_frame_interval)(struct v4l2_subdev *sd,
//                struct v4l2_subdev_frame_interval *interval);
    .s_dv_timings = tw8846_dtv_s_dv_timings,
    .g_dv_timings = tw8846_dtv_g_dv_timings,
    .query_dv_timings = tw8846_dtv_query_dv_timings,
//    int (*g_mbus_config)(struct v4l2_subdev *sd,
//                 struct v4l2_mbus_config *cfg);
//    int (*s_mbus_config)(struct v4l2_subdev *sd,
//                 const struct v4l2_mbus_config *cfg);
//    int (*s_rx_buffer)(struct v4l2_subdev *sd, void *buf,
//               unsigned int *size);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 */

static int tw8846_dtv_propagate_to_csi2(struct tw8846_dtva *dtv)
{
    struct v4l2_subdev *sd;
    struct tw8846_csi2 *tx;
    struct v4l2_bt_timings *bt;
    unsigned int fps;

    pr_debug("In %s\n", __func__);
    sd = tw8846_get_remote_sd(&dtv->pads[TW8846_DTVA_CSI2_SOURCE]);
    if (!sd)
        return -ENOLINK;

    tx = tw8846_sd_to_csi2(sd);
    tx->timings = dtv->timings;  /* update tx->timing.bt here! */
                                    
    if(tx->input == TW8846_CSI2_DTVA1_SINK) {
        tx->format.width = dtv->format.width;    
        tx->format.height = dtv->format.height;    
        tx->format.field = dtv->format.field;
        /* skip tx->format.code */    

        bt = &tx->timings.bt;
        fps = DIV_ROUND_CLOSEST_ULL(bt->pixelclock,
                        V4L2_DV_BT_FRAME_WIDTH(bt) *
                        V4L2_DV_BT_FRAME_HEIGHT(bt));
        pr_debug("In %s tw8846_csi2_set_pixelrate(sd, %dx%d@%d)\n", 
            __func__,bt->width,bt->height,fps);

        return tw8846_csi2_set_pixelrate(sd, bt->width * bt->height * fps);
    }
    return 0;
}


static int tw8846_dtv_enum_mbus_code(struct v4l2_subdev *sd,
                  struct v4l2_subdev_pad_config *cfg,
                  struct v4l2_subdev_mbus_code_enum *code)
{
    pr_err("%s pad:%d index:%d code:0x%x which:0x%x\n",
        __func__, code->pad, code->index, code->code, code->which);

    if(code->index == 0)
        code->code = MEDIA_BUS_FMT_RGB888_1X24; /* BGR order! */
    else if(code->index == 1)
        code->code = MEDIA_BUS_FMT_UYVY8_1X16;
    else
        return -EINVAL;

    return 0;
}

static int tw8846_dtv_get_format(struct v4l2_subdev *sd,
                   struct v4l2_subdev_pad_config *cfg,
                   struct v4l2_subdev_format *sdformat)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct v4l2_mbus_framefmt *mbusformat;
    int ret;

    pr_debug("%s %s pad:%d\n",
            __func__,
            sdformat->which ? "Active":"Try",
            sdformat->pad);

    if (sdformat->pad != TW8846_DTVA_CSI2_SOURCE)
        return -EINVAL;

    if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
        mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
        sdformat->format = *mbusformat;
    } else {
        struct v4l2_dv_timings timings;

        ret = tw8846_dtv_query_dv_timings(&dtv->sd, &timings);
        if(ret) {
            pr_err("%s failed tw8846_dtv_query_dv_timings()\n",__func__);
            return ret;
        }
        dtv->timings = timings;
        dtv->format.width = dtv->timings.bt.width;
        dtv->format.height = dtv->timings.bt.height;
        dtv->format.field = dtv->timings.bt.interlaced ?
            V4L2_FIELD_ALTERNATE : V4L2_FIELD_NONE;

        sdformat->format = dtv->format;
        //pls, do not tw8846_dtv_propagate_pixelrate(dtv, &timings);
        //I will directly set on 'tw8846 4-0044 dtva':1 and 'tw8846 4-0044 tx':2
        //because, TX format can be changed...
    }

    return 0;
}


static int tw8846_dtv_set_format(struct v4l2_subdev *sd,
                   struct v4l2_subdev_pad_config *cfg,
                   struct v4l2_subdev_format *sdformat)
{
    struct tw8846_dtva *dtv = tw8846_sd_to_dtva(sd);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    struct v4l2_mbus_framefmt *mbusformat;

    if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
        pr_debug("%s try_fmt %dx%d code:0x%x\n",
            __func__,
            cfg->try_fmt.width, cfg->try_fmt.height,
            cfg->try_fmt.code);
    else
        pr_debug("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
            __func__,
            sdformat->pad,
            sdformat->format.width, sdformat->format.height,
            sdformat->format.code,
            sdformat->format.field);


    if (sdformat->pad != TW8846_DTVA_CSI2_SOURCE)
        return -EINVAL;

    if (sdformat->which == V4L2_SUBDEV_FORMAT_ACTIVE) {

        if(sdformat->format.width != dtv->timings.bt.width
        || sdformat->format.height != dtv->timings.bt.height) {
            if(state->is_dummy) { /* BK180618 */
                pr_err("%s set with dummy %dx%d\n",
                    __func__,
                    sdformat->format.width,    sdformat->format.height);
            }
            else {
                pr_err("%s incorrect format\n",__func__);
                pr_err("\t width %d->%d height %d->%d\n",
                    sdformat->format.width, dtv->timings.bt.width,
                    sdformat->format.height, dtv->timings.bt.height);
            }
        }
        if(state->is_dummy) {
            if(sdformat->format.field != V4L2_FIELD_NONE) {
                if(sdformat->format.width==1440) { 
                    dtv->double_clocked =1;
                    sdformat->format.width = 720;
                    pr_err("%s double_clocked 1440->720\n", __func__);
                }
            }
        }
        else {
            if(dtv->timings.bt.interlaced) {
/* BK180619
struct v4l2_mbus_framefmt {
    _u32 width;
    _u32 height;
        Image height in pixels. 
        If field is one of V4L2_FIELD_TOP, V4L2_FIELD_BOTTOM or V4L2_FIELD_ALTERNATE 
         then height refers to the number of lines in the field, 
        otherwise it refers to the number of lines in the frame 
         (which is twice the field height for interlaced formats).
        So, we have to use V4L2_FIELD_INTERLACED, not V4L2_FIELD_ALTERNATE!!
    ...
*/
                if(sdformat->format.field != V4L2_FIELD_ALTERNATE)
                    pr_err("%s incorrect field interlaced != FIELD_ALTERNATE\n",__func__);
            }
            else {
                if(sdformat->format.field != V4L2_FIELD_NONE)
                    pr_err("%s incorrect field progress != FIELD_NONE\n",__func__);
            }
        }
        dtv->format.width = sdformat->format.width;
        dtv->format.height = sdformat->format.height;
        dtv->format.code = sdformat->format.code;
        dtv->format.field = sdformat->format.field;

        dtv->timings.bt.width = dtv->format.width;
        dtv->timings.bt.height = dtv->format.height;
        if(dtv->format.field == V4L2_FIELD_NONE)
            dtv->timings.bt.interlaced = 0;
        else
            dtv->timings.bt.interlaced = 1;


        //Propagete to CSI2. If you want to change something on CSI2, set CSI2 again!
        tw8846_dtv_propagate_to_csi2(dtv);

        return 0;
    }

    mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
    *mbusformat = sdformat->format;

    return 0;
}

static bool tw8846_dtv_check_dv_timings(const struct v4l2_dv_timings *timings,
                      void *hdl)
{
    const struct tw8846_dtv_video_standards *stds =
        tw8846_dtv_video_standards;
    unsigned int i;

    for (i = 0; stds[i].timings.bt.width; i++)
        if (v4l2_match_dv_timings(timings, &stds[i].timings, 0, false))
            return true;

    return false;
}

static int tw8846_dtv_enum_dv_timings(struct v4l2_subdev *sd,
                    struct v4l2_enum_dv_timings *timings)
{
    return v4l2_enum_dv_timings_cap(timings, &tw8846_dtv_timings_cap,
                    tw8846_dtv_check_dv_timings, NULL);
}

static int tw8846_dtv_dv_timings_cap(struct v4l2_subdev *sd,
                       struct v4l2_dv_timings_cap *cap)
{
    *cap = tw8846_dtv_timings_cap;
    return 0;
}

static const struct v4l2_subdev_pad_ops tw8846_pad_ops_dtv = {
//    int (*init_cfg)(struct v4l2_subdev *sd,
//            struct v4l2_subdev_pad_config *cfg);
    .enum_mbus_code = tw8846_dtv_enum_mbus_code,
//    int (*enum_frame_size)(struct v4l2_subdev *sd,
//                   struct v4l2_subdev_pad_config *cfg,
//                   struct v4l2_subdev_frame_size_enum *fse);
//    int (*enum_frame_interval)(struct v4l2_subdev *sd,
//                   struct v4l2_subdev_pad_config *cfg,
//                   struct v4l2_subdev_frame_interval_enum *fie);
    .get_fmt = tw8846_dtv_get_format,
    .set_fmt = tw8846_dtv_set_format,
//    int (*get_selection)(struct v4l2_subdev *sd,
//                 struct v4l2_subdev_pad_config *cfg,
//                 struct v4l2_subdev_selection *sel);
//    int (*set_selection)(struct v4l2_subdev *sd,
//                 struct v4l2_subdev_pad_config *cfg,
//                 struct v4l2_subdev_selection *sel);
//    int (*get_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//    int (*set_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
    .dv_timings_cap = tw8846_dtv_dv_timings_cap,
    .enum_dv_timings = tw8846_dtv_enum_dv_timings,
#ifdef CONFIG_MEDIA_CONTROLLER
//    int (*link_validate)(struct v4l2_subdev *sd, struct media_link *link,
//                 struct v4l2_subdev_format *source_fmt,
//                 struct v4l2_subdev_format *sink_fmt);
#endif /* CONFIG_MEDIA_CONTROLLER */
//    int (*get_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,
//                  struct v4l2_mbus_frame_desc *fd);
//    int (*set_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,
//                  struct v4l2_mbus_frame_desc *fd);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */

static const struct v4l2_subdev_ops tw8846_ops_dtv = {
    .core = &tw8846_core_ops_dtv,
    .video = &tw8846_video_ops_dtv,
    .pad = &tw8846_pad_ops_dtv,
};

/* -----------------------------------------------------------------------------
 * Controls
 */

static const char * const dtv_ctrl_patgen_menu[] = {
    "Disabled",
    "White Border",
    "White Cross",
    "Gray Ramp",
    "Blue (YUV)",
    "Blue (RGB)",
    "White Checker",
    "Diagonal1",
    "Diagonal2",
    "Gray Raster"
};

/* REG056[7] 1:Enable */
/* REG053[3:0] patterns */
static int tw8846_dtv_s_ctrl(struct v4l2_ctrl *ctrl)
{
    struct tw8846_dtva *dtv = tw8846_ctrl_to_dtva(ctrl);
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);
    struct i2c_client *client = state->client;
    int ret;
    u8 pattern;
    u8 tmp;

    if(state->is_dummy)
        return 0;

    switch (ctrl->id) {
    case V4L2_CID_TEST_PATTERN:
        pattern = ctrl->val;
        if(pattern) {
            pattern--;
            WriteTW88(client, 0xFF, 0);
            WriteTW88(client, 0x56, ReadTW88(client, 0x56) | 0x80);
            tmp = ReadTW88(client, 0x53) & ~0x0F;
            WriteTW88(client,0x53, tmp | pattern);
        }
        else {
            WriteTW88(client, 0xFF, 0);
            WriteTW88(client, 0x56, ReadTW88(client, 0x56) & ~0x80);
        }
        ret = 0;
        break;
    default:
        return -EINVAL;
    }

    return ret;
}

static const struct v4l2_ctrl_ops tw8846_dtv_ctrl_ops = {
    .s_ctrl = tw8846_dtv_s_ctrl,
};

static int tw8846_dtv_init_controls(struct tw8846_dtva *dtv)
{
    struct tw8846_state *state = tw8846_dtva_to_state(dtv);

    v4l2_ctrl_handler_init(&dtv->ctrl_hdl, 1);

    /* Use our mutex for the controls */
    dtv->ctrl_hdl.lock = &state->mutex;

    v4l2_ctrl_new_std_menu_items(&dtv->ctrl_hdl, &tw8846_dtv_ctrl_ops,
                     V4L2_CID_TEST_PATTERN,
                     ARRAY_SIZE(dtv_ctrl_patgen_menu) - 1,
                     0, 0, dtv_ctrl_patgen_menu);

    dtv->sd.ctrl_handler = &dtv->ctrl_hdl;
    if (dtv->ctrl_hdl.error) {
        v4l2_ctrl_handler_free(&dtv->ctrl_hdl);
        return dtv->ctrl_hdl.error;
    }

    return v4l2_ctrl_handler_setup(&dtv->ctrl_hdl);
}

int tw8846_dtva_init(struct tw8846_state *state, struct tw8846_dtva *dtv)
{
    static const struct v4l2_dv_timings cea1280x720 =
        V4L2_DV_BT_CEA_1280X720P60;
    int ret;

    dtv->csi2_input = TW8846_DTVA1_SINK;
    dtv->mode = 0; /*24bit*/
    dtv->vp1_input = TW8846_DTVA_NR_PADS; /* BKTODO: do it later */
    dtv->vp2_input = TW8846_DTVA_NR_PADS; /* BKTODO: do it later */
    dtv->streaming = false;

    dtv->timings = cea1280x720;
    dtv->format.width = dtv->timings.bt.width;
    dtv->format.height = dtv->timings.bt.height;
    dtv->format.code = MEDIA_BUS_FMT_RGB888_1X24;
    dtv->format.field = dtv->timings.bt.interlaced ?
            V4L2_FIELD_ALTERNATE : V4L2_FIELD_NONE;
    dtv->format.colorspace = V4L2_COLORSPACE_REC709;
    dtv->aspect_ratio.numerator = 16;
    dtv->aspect_ratio.denominator = 9;

    tw8846_subdev_init(&dtv->sd, state, &tw8846_ops_dtv,
                MEDIA_ENT_F_IO_DTV, "dtva");
    pr_err("%s %s\n",__func__, dtv->sd.name); 

    //tw8846_dtv_s_input(dtv, dtv->csi2_input); /*BKTODO */

#ifdef TW8846_REDUCE_LINKS
    dtv->pads[TW8846_DTVA1_SINK].flags = MEDIA_PAD_FL_SINK;
    dtv->pads[TW8846_DTVA_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
#else
    dtv->pads[TW8846_DTVA1_SINK].flags = MEDIA_PAD_FL_SINK;
    dtv->pads[TW8846_DTVA2_SINK].flags = MEDIA_PAD_FL_SINK;
    dtv->pads[TW8846_DTVA_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
    dtv->pads[TW8846_DTVA_VP1_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
    dtv->pads[TW8846_DTVA_VP2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
#endif

    ret = media_entity_pads_init(&dtv->sd.entity,
                     TW8846_DTVA_NR_PADS, dtv->pads);
    if (ret)
        return ret;

    ret = tw8846_dtv_init_controls(dtv);
    if (ret)
        goto err_free_media;

    tw8846_measure_init(state, TW8846_MEASURE_SRC_DTVA1);

    pr_debug("In %s success!\n",__func__);

    return 0;

err_free_media:
    media_entity_cleanup(&dtv->sd.entity);

    return ret;
}

void tw8846_dtva_cleanup(struct tw8846_dtva *dtv)
{
    v4l2_device_unregister_subdev(&dtv->sd);
    media_entity_cleanup(&dtv->sd.entity);
    v4l2_ctrl_handler_free(&dtv->ctrl_hdl);
}
