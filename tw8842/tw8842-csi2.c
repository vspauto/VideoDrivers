/*
 * Driver for Renesas TW8842 CSI2 Transmitter
 *
 * Copyright (C) 2018 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 *
 * Authors:
 *  Brian Kang <brian.kang.ry@renesas.com>
 */

#define DEBUG

#include <linux/module.h>
#include <linux/mutex.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-ioctl.h>
#include <linux/delay.h>
#include "tw8842.h"

#define    bk_pr_err(fmt,args...) pr_err(fmt,##args)
#define    bk_pr_debug(fmt,args...) pr_debug(fmt,##args)

/**
 * tw8842_mipi_check
 *
 * R0F0[6]      PLL_LOCK_3 1=PLL Locked.
 * R0F3[7:0]    SSPLL_3 Feedback-Divider (M-Divider).
 * R694[7]      MIPI_ON.
 * R694[2:0]R695[7:0] Detected PIC_HEIGHT
 */
static int tw8842_mipi_check(struct tw8842_state *state, struct v4l2_mbus_framefmt *format)
{
    struct i2c_client *client = state->client;
    volatile u8 bTemp;
    volatile u16 wTemp = 0;
    int i;
    int format_height;
    int f_MIPI_ON=0;
    int f_PLOCK_3=0;
    int f_PIC_HEIGHT=0;

    if(state->is_dummy) {
        return 0;
    }        
    
    format_height = format->height;
    if(format->field > V4L2_FIELD_NONE) {
        format_height = format->height / 2;    
    }
    
    WriteTW8842(client, 0xFF, 0);
    ReadTW8842(client, 0xF3, (u8 *)&bTemp);
    if(bTemp <= 7)
        pr_err("Err tw8842 PLLM, M is too small. R0F3=%d\n", bTemp);

    /* wait---max 100ms */
    for(i=0; i < 1000; i++) {
        ReadTW8842(client, 0xF0, (u8 *)&bTemp);
        bTemp &= 0x40;
        if(bTemp)
            break;
        usleep_range(100,200);
    }
    bk_pr_debug("%s wait PLLM(PLL_LOCK_3) %d\n",__func__, i);
    if(bTemp == 0)
        pr_err("Err %s PLL_LOCK_3\n",__func__);


    WriteTW8842(client, 0xFF, 6);
    /* wait---max 33.3ms */
    for(i=0; i < 333; i++) {
        if(f_MIPI_ON == 0) {
            ReadTW8842(client, 0x94, (u8 *)&bTemp);
            bTemp &= 0x80;
            if(bTemp) {
                f_MIPI_ON = 1;
                bk_pr_debug("%s wait MIPI_ON %d\n",__func__, i);                    
            }        
        }
        if(f_PLOCK_3 == 0) {    
            ReadTW8842(client, 0xA7, (u8 *)&bTemp);
            bTemp &= 0x80;
            if(bTemp) {
                f_PLOCK_3 = 1;
                bk_pr_debug("%s wait PLLM Phase (PLOCK_3) %d\n",__func__, i);
            }                
        }
        if(f_PIC_HEIGHT==0) {
            ReadTW8842(client, 0x94, (u8 *)&bTemp);
            wTemp = bTemp & 0x07;
            wTemp <<= 8; 
            ReadTW8842(client, 0x95, (u8 *)&bTemp);
            wTemp |= bTemp;
            if(wTemp == format_height) {
                f_PIC_HEIGHT = 1;
                bk_pr_debug("%s PIC_HEIGHT:%d loop:%d\n",__func__,wTemp,i);     
            } 
        }
        
        if((f_MIPI_ON==1) 
        && (f_PLOCK_3==1)
        && (f_PIC_HEIGHT==1)) {
            break;
        }
        
        usleep_range(100,200);
    }
    
    if(f_MIPI_ON == 0) {
        pr_err("Err %s MIPI_ON\n",__func__);  
    }
    if(f_PLOCK_3 == 0) {  
        pr_err("Err %s PLOCK_3\n",__func__);  
    }
    if(f_PIC_HEIGHT==0) {
        pr_err("Err %s PIC_HEIGHT %d != %d\n",__func__, format_height, wTemp);  
    }
    

    return 0;    
}

/**
 * tw8842_mipi_pll_reset
 *
 * R0DE[2]  PLL3_RST. 0 = Normal operation
 * R0F0[6]  PLL_LOCK_3 1=PLL Locked.
 */
 #if 0
static int tw8842_mipi_pll_reset(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    volatile u8 bTemp;
    int i;

    if(state->is_dummy) {
        return 0;
    }        

    bk_pr_debug("tw8842 reset pllm\n");

    WriteTW8842(client, 0xFF, 0);
    ReadTW8842(client, 0xDE, (u8 *)&bTemp);
    WriteTW8842(client, 0xDE, bTemp | 0x04);
    WriteTW8842(client, 0xDE, bTemp & ~0x04);

    /* wait---max 100ms */
    for(i=0; i < 1000; i++) {
        ReadTW8842(client, 0xF0, (u8 *)&bTemp);
        bTemp &= 0x40;
        if(bTemp)
            break;
        usleep_range(100,200); //udelay(100);
    }
    bk_pr_debug("wait PLLM %d\n",i);
    if(bTemp == 0)
        pr_err("ERROR %s PLL_LOCK_3\n",__func__);

    return 0;    
}
#endif


/* -----------------------------------------------------------------------------
 * v4l2_subdev_internal_ops
 */
 
/**
 *
 */ 
static int tw8842_csi2_registered(struct v4l2_subdev *sd)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tx->state;
    struct v4l2_device *v4l2_dev;
    struct v4l2_subdev *src;
    int ret;
    int enabled;

    tw_err(state, "Registered %s (%s)", "TX", sd->name);

    v4l2_dev = sd->v4l2_dev;

    /* AFE:0 */
    src = &state->afe.sd;
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input == TW8842_CSI2_AFE_SINK)
        enabled |= MEDIA_LNK_FL_ENABLED;
    if (!src->v4l2_dev) {
        ret = v4l2_device_register_subdev(v4l2_dev, src);
        if (ret) {
            pr_err("%s err @%d\n",__func__,__LINE__);
            return ret;
        }
    }
    ret = media_create_pad_link(
        &src->entity, TW8842_AFE_CSI2_SOURCE,
        &tx->sd.entity, TW8842_CSI2_AFE_SINK,
        enabled);
    if(ret) {
        pr_err("%s err @%d\n",__func__,__LINE__);
        return ret;
    }

    /* MIPIRX:1 */
    src = &state->mipirx.sd;
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input == TW8842_CSI2_MIPIRX_SINK)
        enabled |= MEDIA_LNK_FL_ENABLED;
    if (!src->v4l2_dev) {
        ret = v4l2_device_register_subdev(v4l2_dev, src);
        if (ret) {
            pr_err("%s err @%d\n",__func__,__LINE__);
            return ret;
        }
    }
    ret = media_create_pad_link(
        &src->entity, TW8842_MIPIRX_CSI2_SOURCE,
        &tx->sd.entity, TW8842_CSI2_MIPIRX_SINK,
        enabled);
    if(ret) {
        pr_err("%s err @%d\n",__func__,__LINE__);
        return ret;
    }

    /* DTVA:2 */
    src = &state->dtva.sd;
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input == TW8842_CSI2_DTVA_SINK)
        enabled |= MEDIA_LNK_FL_ENABLED;
    if (!src->v4l2_dev) {
        ret = v4l2_device_register_subdev(v4l2_dev, src);
        if (ret) {
            pr_err("%s err @%d\n",__func__,__LINE__);
            return ret;
        }
    }
    ret = media_create_pad_link(
        &src->entity, TW8842_DTVA_CSI2_SOURCE,
        &tx->sd.entity, TW8842_CSI2_DTVA_SINK,
        enabled);
    if(ret) {
        pr_err("%s err @%d\n",__func__,__LINE__);
        return ret;
    }

    /* DTVB:3 */
    src = &state->dtvb.sd;
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input == TW8842_CSI2_DTVB_SINK)
        enabled |= MEDIA_LNK_FL_ENABLED;
    if (!src->v4l2_dev) {
        ret = v4l2_device_register_subdev(v4l2_dev, src);
        if (ret) {
            pr_err("%s err @%d\n",__func__,__LINE__);
            return ret;
        }
    }
    ret = media_create_pad_link(
        &src->entity, TW8842_DTVB_CSI2_SOURCE,
        &tx->sd.entity, TW8842_CSI2_DTVB_SINK,
        enabled);
    if(ret) {
        pr_err("%s err @%d\n",__func__,__LINE__);
        return ret;
    }

    /* LVDSRX1:4 */
    src = &state->lvdsrx1.sd;
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input == TW8842_CSI2_LVDSRX1_SINK)
        enabled |= MEDIA_LNK_FL_ENABLED;
    if (!src->v4l2_dev) {
        ret = v4l2_device_register_subdev(v4l2_dev, src);
        if (ret) {
            pr_err("%s err @%d\n",__func__,__LINE__);
            return ret;
        }
    }
    ret = media_create_pad_link(
        &src->entity, TW8842_LVDSRX1_CSI2_SOURCE,
        &tx->sd.entity, TW8842_CSI2_LVDSRX1_SINK,
        enabled);
    if(ret) {
        pr_err("%s err @%d\n",__func__,__LINE__);
        return ret;
    }

    /* LVDSRX2:5 */
    src = &state->lvdsrx2.sd;
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input == TW8842_CSI2_LVDSRX2_SINK)
        enabled |= MEDIA_LNK_FL_ENABLED;
    if (!src->v4l2_dev) {
        ret = v4l2_device_register_subdev(v4l2_dev, src);
        if (ret) {
            pr_err("%s err @%d\n",__func__,__LINE__);
            return ret;
        }
    }
    ret = media_create_pad_link(
        &src->entity, TW8842_LVDSRX2_CSI2_SOURCE,
        &tx->sd.entity, TW8842_CSI2_LVDSRX2_SINK,
        enabled);
    if(ret) {
        pr_err("%s err @%d\n",__func__,__LINE__);
        return ret;
    }

    return 0;
}

/**
 *
 */ 
static int tw8842_csi2_change_sink_pad_link(struct v4l2_subdev *sd)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tx->state;
    struct media_pad *source_pad;
    struct media_link *link;
    int enabled;
    int ret;

    /* AFE:0 */
    source_pad = &state->afe.pads[TW8842_AFE_CSI2_SOURCE];
    link = media_entity_find_link(source_pad,
                &tx->pads[TW8842_CSI2_AFE_SINK]);
    if (link == NULL)
        return -EINVAL;

    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input==TW8842_CSI2_AFE_SINK) 
        enabled |= MEDIA_LNK_FL_ENABLED;
    ret = media_entity_setup_link(link, enabled);
    if(ret)
        return -EINVAL;
    
    /* MIPIRX:1 */
    source_pad = &state->mipirx.pads[TW8842_MIPIRX_CSI2_SOURCE];
    link = media_entity_find_link(source_pad,
                &tx->pads[TW8842_CSI2_MIPIRX_SINK]);
    if (link == NULL)
        return -EINVAL;
        
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input==TW8842_CSI2_MIPIRX_SINK) 
        enabled |= MEDIA_LNK_FL_ENABLED;
    ret = media_entity_setup_link(link, enabled);
    if(ret)
        return -EINVAL;

    /* DTVA:2 */
    source_pad = &state->dtva.pads[TW8842_DTVA_CSI2_SOURCE];
    link = media_entity_find_link(source_pad,
                &tx->pads[TW8842_CSI2_DTVA_SINK]);
    if (link == NULL)
        return -EINVAL;
        
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input==TW8842_CSI2_DTVA_SINK) 
        enabled |= MEDIA_LNK_FL_ENABLED;
    ret = media_entity_setup_link(link, enabled);
    if(ret)
        return -EINVAL;

    /* DTVB:3 */
    source_pad = &state->dtvb.pads[TW8842_DTVB_CSI2_SOURCE];
    link = media_entity_find_link(source_pad,
                &tx->pads[TW8842_CSI2_DTVB_SINK]);
    if (link == NULL)
        return -EINVAL;
        
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input==TW8842_CSI2_DTVB_SINK) 
        enabled |= MEDIA_LNK_FL_ENABLED;
    ret = media_entity_setup_link(link, enabled);
    if(ret)
        return -EINVAL;

    /* LVDSRX1:4 */
    source_pad = &state->lvdsrx1.pads[TW8842_LVDSRX1_CSI2_SOURCE];
    link = media_entity_find_link(source_pad,
                &tx->pads[TW8842_CSI2_LVDSRX1_SINK]);
    if (link == NULL)
        return -EINVAL;

    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input==TW8842_CSI2_LVDSRX1_SINK) 
        enabled |= MEDIA_LNK_FL_ENABLED;
    ret = media_entity_setup_link(link, enabled);
    if(ret)
        return -EINVAL;

    /* LVDSRX2:5 */
    source_pad = &state->lvdsrx2.pads[TW8842_LVDSRX2_CSI2_SOURCE];
    link = media_entity_find_link(source_pad,
                &tx->pads[TW8842_CSI2_LVDSRX2_SINK]);
    if (link == NULL)
        return -EINVAL;
        
    enabled = MEDIA_LNK_FL_NOT_RVIN;
    if(tx->input==TW8842_CSI2_LVDSRX2_SINK) 
        enabled |= MEDIA_LNK_FL_ENABLED;
    ret = media_entity_setup_link(link, enabled);
    if(ret)
        return -EINVAL;

    return 0;
}


static const struct v4l2_subdev_internal_ops tw8842_csi2_internal_ops = {
    .registered = tw8842_csi2_registered,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_core_ops
 */
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
static int tw8842_csi2_core_g_register(struct v4l2_subdev *sd, struct v4l2_dbg_register *reg)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tw8842_csi2_to_state(tx);
    struct i2c_client *client = state->client;

    if(state->is_dummy) {
        reg->val =0xBF;
        return 0;
    }

    if(reg->match.addr != TW8842_I2C_IO)
        return -EINVAL;

    ReadTW8842(client, (u8)reg->reg, (u8 *)&reg->val);
    reg->val &= 0x00FF;
    return 0;        
}
static int tw8842_csi2_core_s_register(struct v4l2_subdev *sd, const struct v4l2_dbg_register *reg)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tw8842_csi2_to_state(tx);
    struct i2c_client *client = state->client;

    if(state->is_dummy) {
        return 0;
    }

    if(reg->match.addr != TW8842_I2C_IO)
        return -EINVAL;

    WriteTW8842(client, (u8)reg->reg, (u8)reg->val);
    return 0;
}
#endif

static int tw8842_mipi_power_check(struct tw8842_state *state)
{
    struct tw8842_csi2 *tx = &state->tx;
    struct i2c_client *client = state->client;
    volatile u8 bTemp;
    volatile u16 wTemp = 0;
    int i;
    int format_height;
    int f_MIPI_ON=0;
    int f_PLOCK_3=0;
    int f_PIC_HEIGHT=0;

    if(state->is_dummy)
        return 0;

    format_height = tx->format.height;
    if(tx->input == TW8842_CSI2_AFE_SINK)
        format_height /= 2;        
    bk_pr_debug("%s input:%d height %d\n",__func__, 
        tx->input, tx->format.height);                    


    WriteTW8842(client, 0xFF, 6);
    /* wait---max 33.3ms */
    for(i=0; i < 333; i++) {
        if(f_MIPI_ON == 0) {
            ReadTW8842(client, 0x94, (u8 *)&bTemp);
            bTemp &= 0x80;
            if(bTemp) {
                f_MIPI_ON = 1;
                bk_pr_debug("%s wait MIPI_ON %d\n",__func__, i);                    
            }        
        }
        if(f_PLOCK_3 == 0) {    
            ReadTW8842(client, 0xA7, (u8 *)&bTemp);
            bTemp &= 0x80;
            if(bTemp) {
                f_PLOCK_3 = 1;
                bk_pr_debug("%s wait PLLM Phase (PLOCK_3) %d\n",__func__, i);
            }                
        }
        if(f_PIC_HEIGHT==0) {
            ReadTW8842(client, 0x94, (u8 *)&bTemp);
            wTemp = bTemp & 0x07;
            wTemp <<= 8; 
            ReadTW8842(client, 0x95, (u8 *)&bTemp);
            wTemp |= bTemp;
            bk_pr_debug("%s PIC_HEIGHT:%d loop:%d\n",__func__,wTemp,i);    
            if(wTemp == format_height) {
                f_PIC_HEIGHT = 1;
                //bk_pr_debug("%s PIC_HEIGHT:%d loop:%d\n",__func__,wTemp,i);
                bk_pr_debug("%s PIC_HEIGHT:%d FOUND!!\n",__func__,wTemp);     
            } 
        }
        
        if((f_MIPI_ON==1) 
        && (f_PLOCK_3==1)
        && (f_PIC_HEIGHT==1)) {
            break;
        }
        
        usleep_range(100,200);
    }
    
    if(f_MIPI_ON == 0) {
        pr_err("Err %s MIPI_ON\n",__func__);  
    }
    if(f_PLOCK_3 == 0) {  
        pr_err("Err %s PLOCK_3\n",__func__);  
    }
    if(f_PIC_HEIGHT==0) {
        pr_err("Err %s PIC_HEIGHT %d != %d\n",__func__, format_height, wTemp);  
    }
    
    return 0;    
}
 
 
 
static int tw8842_csi2_core_s_power(struct v4l2_subdev *sd, int on)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tw8842_csi2_to_state(tx);
    struct i2c_client *client = state->client;
    
    bk_pr_debug("%s on:%d\n",__func__, on);

    if(state->is_dummy)
        return 0;

    state->mipi_power = on;
    tw8842_mipi_power(state, on);
    if(on) {        
        tw8842_mipi_power_check(state);
        if(tx->input == TW8842_CSI2_AFE_SINK) {
            /* for FieldOrder. Clear FrameNum */
            tw8842_mipi_reset(state,0);
            tw8842_wait_afe_field(state, 1);
            tw8842_mipi_reset(state,1);
        }     
    }        
    return 0;
}


static const struct v4l2_subdev_core_ops tw8842_csi2_core_ops = {
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
    .g_register = tw8842_csi2_core_g_register,
    .s_register = tw8842_csi2_core_s_register,
#endif
    .s_power    = tw8842_csi2_core_s_power,
};



/* -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 */

/**
 *
 * R00A[3]     0 = MIPIRX, 1 = DTVA
 * R00A[1:0]   00  LVDS1 or LVDS2
 *             11  DTVB          
 *
 * R040[3:0]    IPSEL_1. VP1 input source selection
 *              0 = Decoder 1 = MIPIRX 2 = DTV-A 3 = Reserved
 *              4 = DTV-B 5 = Reserved 6 = LVDSRX1 (Single/Dual Pixel) 7 = LVDSRX2 (Single Pixel)
 *              8~15 = Reserved
 * R64B[6]     0=for DTVB, 1=Enable LVDSRX1
 * R65B[6]     0=for DTVB, 1=Enable LVDSRX2
 * R65B[7]     PowerDown LVDSRX2. If 0, it makes a incorrect DTVB clock. DTVB need "1".
 *
 * R660[3:0]    IPSEL_MP.
 *              0 = Decoder, 1 = MIPIRX, 2 = DTV-A, 3 = Reserved
 *              4 = DTV-B,   5 = Reserved, 6 = LVDSRX1 (Single/Dual Pixel) 7 = LVDSRX2 (Single Pixel)
 *              8~15 = Reserved
 *
 * R6C0[7]     PD_MIPIRX 0=Enable/Power-up MIPIRX.
 * R6D1[6]     MIPIRX_SRSTB. 1= Normal Operation
 * R6D1[4]     MIPIRX_EN. 1=Enable MIPIRX
 * R6E0[1]     UIPDE. MIPIRX use input DC or HActive.
 * R6EA[7:0]   PWD_.. Power down DPHYRX clock, data.
 * R6EC[7:6]   DPHYRX Continus byte-clock.
 */
 
/**
 * @see s_routing
 *
 *  Note: Need twice because of v4l2-ctl Bug :)
 *  v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '1 -> 6 [1]'
 *  v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '1 -> 6 [1]'
 *
 *
 * If it was '3 -> 6 [1]', execute below first to make mc happy.
 *  v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '3 -> 6 [0]' 
 */  
static int tw8842_csi2_s_routing(struct v4l2_subdev *sd, u32 input, u32 output, u32 config)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tw8842_csi2_to_state(tx);
    struct i2c_client *client = state->client;
    u8 tmp;
    int ret = 0;

    mutex_lock(&state->mutex);
    if(input >= TW8842_CSI2_SOURCE) {
        pr_err("Err %s input %d too big\n",__func__,input);
        input = TW8842_CSI2_DTVA_SINK; //BKTODO
    }    

    if(tx->input != input) {
        /* save */
        tx->input = input;        

        if(state->is_dummy ==0) {     
            tw8842_mipi_set_input(state);        
            tw8842_scaler_set_input(state);

            /* change PIN mux */
            WriteTW8842(client, 0xFF,0x00);
            ReadTW8842(client, 0x0A, &tmp);
            switch(tx->input) {
            case TW8842_CSI2_MIPIRX_SINK:                
                tmp &= ~0x08;    
                break;
            case TW8842_CSI2_DTVA_SINK:
                tmp |= 0x08;    
                break;
            case TW8842_CSI2_DTVB_SINK:     
                tmp |= 0x03;
                break;
            case TW8842_CSI2_LVDSRX1_SINK:     
            case TW8842_CSI2_LVDSRX2_SINK:     
                tmp &= ~0x03;                    
                break;
            default: 
                break;            
            }
            WriteTW8842(client, 0x0A, tmp); 

            //BK181115 control R64B[7] & R65B[7]. 
            //R65B[7] make a incorrect DTVB clock.
            WriteTW8842(client, 0xFF,0x06);
            switch(tx->input) {
            case TW8842_CSI2_DTVB_SINK: 
                ReadTW8842(client, 0x4B, &tmp); 
                tmp &= ~0x40;
                WriteTW8842(client, 0x4B, tmp | 0x80);
                ReadTW8842(client, 0x5B, &tmp); 
                tmp &= ~0x40;
                WriteTW8842(client, 0x5B, tmp | 0x80);
                break;
            case TW8842_CSI2_LVDSRX1_SINK:
                ReadTW8842(client, 0x4B, &tmp);
                tmp |= 0x40; 
                WriteTW8842(client, 0x4B, tmp & ~0x80);
                break;    
            case TW8842_CSI2_LVDSRX2_SINK:     
                ReadTW8842(client, 0x5B, &tmp); 
                tmp |= 0x40;
                WriteTW8842(client, 0x5B, tmp & ~0x80);
                break;
            default:
                break;
            }

            switch(tx->input) {
            case TW8842_CSI2_MIPIRX_SINK:
                /* power-up mipi-rx */
                WriteTW8842(client, 0xFF, 0x06);
                ReadTW8842(client, 0xC0, &tmp);
                WriteTW8842(client, 0xC0, tmp & ~0x80);
                ReadTW8842(client, 0xD1, &tmp);
                WriteTW8842(client, 0xD1, tmp |  0x10);
                ReadTW8842(client, 0xE0, &tmp);
                WriteTW8842(client, 0xE0, tmp |  0x02);
                WriteTW8842(client, 0xEA, 0x00);
                /* continous clock */
                ReadTW8842(client, 0xEC, &tmp);
                WriteTW8842(client, 0xEC, tmp |  0xC0);
                /* reset MIPIRX */
                ReadTW8842(client, 0xD1, &tmp);
                WriteTW8842(client, 0xD1, tmp & ~0x40);
                usleep_range(1000,2000); /* 1~2ms */
                WriteTW8842(client, 0xD1, tmp |  0x40);
                /* change MIPI lane at set_format() pad:0 */
                break; 
            case TW8842_CSI2_DTVA_SINK: 
                /* power-down mipi-rx */
                WriteTW8842(client, 0xFF, 0x06);
                ReadTW8842(client, 0xC0, &tmp);
                WriteTW8842(client, 0xC0, tmp |  0x80);
                ReadTW8842(client, 0xD1, &tmp);
                WriteTW8842(client, 0xD1, tmp & ~0x10);
                WriteTW8842(client, 0xEA, 0x7F);
                break;
            default:
                break;
            }
        }
        ret = tw8842_csi2_change_sink_pad_link(sd); 
        if(ret)
            pr_err("Err %s:tw8842_csi2_change_sink_pad_link() FAIL\n", __func__);
    }
    mutex_unlock(&state->mutex);
    return ret;
}

/**
 * @see g_routing
 * command:
 *  v4l2-ctl -d  /dev/v4l-subdev7 --g-routing
 */ 
static int tw8842_csi2_g_routing(struct v4l2_subdev *sd, u32 *input, u32 *output, u32 *config)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);

    if(input==0
    || output==0
    || config==0) {
        pr_err("Err %s: FAIL\n", __func__);
        return -EINVAL;
    }

    *input = tx->input;
    *output = TW8842_CSI2_SOURCE;
    *config = 1;

    return 0;    
}

/**
 *
 */ 
static int tw8842_csi2_g_std(struct v4l2_subdev *sd, v4l2_std_id *std)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tx->state;
    struct v4l2_subdev *src = NULL;

    switch(tx->input) {
    case TW8842_CSI2_AFE_SINK:        
        src = &state->afe.sd; 
        break;
    case TW8842_CSI2_MIPIRX_SINK:
        src = &state->mipirx.sd; 
        break;
    case TW8842_CSI2_DTVA_SINK:
        src = &state->dtva.sd; 
        break;
    case TW8842_CSI2_DTVB_SINK:
        src = &state->dtvb.sd; 
        break;
    case TW8842_CSI2_LVDSRX1_SINK:
        src = &state->lvdsrx1.sd; 
        break;
    case TW8842_CSI2_LVDSRX2_SINK:
        src = &state->lvdsrx2.sd; 
        break;
    default:
        src = NULL;
    }

    if (!src)
        return -EPIPE;

    return v4l2_subdev_call(src, video, g_std, std);
}

/**
 * @see s_stream
 */ 
static int tw8842_csi2_s_stream(struct v4l2_subdev *sd, int enable)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct v4l2_subdev *src;
    struct tw8842_state *state = tx->state;

    bk_pr_debug("%s enable:%d, tx->input:%d\n", __func__, enable, tx->input);

    switch(tx->input) {
    case TW8842_CSI2_AFE_SINK:        
        src = &state->afe.sd; 
        break;
    case TW8842_CSI2_MIPIRX_SINK:
        src = &state->mipirx.sd; 
        break;
    case TW8842_CSI2_DTVA_SINK:
        src = &state->dtva.sd; 
        break;
    case TW8842_CSI2_DTVB_SINK:
        src = &state->dtvb.sd; 
        break;
    case TW8842_CSI2_LVDSRX1_SINK:
        src = &state->lvdsrx1.sd; 
        break;
    case TW8842_CSI2_LVDSRX2_SINK:
        src = &state->lvdsrx2.sd; 
        break;
    default:
        src = NULL;
    }

    if (!src)
        return -EPIPE;

    return v4l2_subdev_call(src, video, s_stream, enable);
}

/**
 * @see g_frame_interval    VIDIOC_SUBDEV_G_FRAME_INTERVAL
 *
 * command
 *    v4l2-ctl -d /dev/v4l-subdev7 --get-subdev-fps 6
 */
static int tw8842_csi2_g_frame_interval(struct v4l2_subdev *sd,
                struct v4l2_subdev_frame_interval *fi)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);

    if (!fi) {
        pr_err("%s EINVAL\n", __func__);
        return -EINVAL;
    }

    tw8842_convert_fps_from_internal100(fi, &tx->fi);  
    bk_pr_debug("In %s @%d/%d\n", __func__,
        fi->interval.numerator,
        fi->interval.denominator);


    return 0;
}
/**
 * @see s_frame_interval VIDIOC_SUBDEV_S_FRAME_INTERVAL
 * command:
 *    v4l2-ctl -d /dev/v4l-subdev7 --set-subdev-fps pad=6,fps=60
 *    v4l2-ctl -d /dev/v4l-subdev7 --set-subdev-fps pad=6,fps=59.94
 *
 *  or use @numerator/denominator on s_format
 *  For example, 
 *      media-ctl -V "'tw8842 4-0044 tx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
 *  In this case, ignore set_format routine.    
 */
static int tw8842_csi2_s_frame_interval(struct v4l2_subdev *sd,
                struct v4l2_subdev_frame_interval *fi)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);

    if (!fi) {
        pr_err("%s EINVAL\n", __func__);
        return -EINVAL;
    }

    tw8842_convert_fps_to_internal100(&tx->fi, fi);
    bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
        fi->interval.numerator,
        fi->interval.denominator,
        tx->fi.interval.numerator,
        tx->fi.interval.denominator);

    return 0;
}


/**
 * @g_mbus_config: get supported mediabus configurations
 *
 * command
 *  v4l2-ctl -d  /dev/v4l-subdev7 --g-mbus
 */
static int tw8842_csi2_g_mbus_config(struct v4l2_subdev *sd,
                    struct v4l2_mbus_config *cfg)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);

    memset(cfg, 0, sizeof(struct v4l2_mbus_config));

    cfg->type = V4L2_MBUS_CSI2_DPHY;
    cfg->flags = 0;

    switch(tx->lane) {
    case 1:    
        cfg->flags |= V4L2_MBUS_CSI2_1_LANE; 
        break;
    case 2: 
        cfg->flags |= V4L2_MBUS_CSI2_1_LANE; 
        cfg->flags |= V4L2_MBUS_CSI2_2_LANE; 
        break;
    case 3:
        cfg->flags |= V4L2_MBUS_CSI2_1_LANE; 
        cfg->flags |= V4L2_MBUS_CSI2_2_LANE; 
        cfg->flags |= V4L2_MBUS_CSI2_3_LANE; 
        break;
    case 4:
        cfg->flags |= V4L2_MBUS_CSI2_1_LANE; 
        cfg->flags |= V4L2_MBUS_CSI2_2_LANE; 
        cfg->flags |= V4L2_MBUS_CSI2_3_LANE; 
        cfg->flags |= V4L2_MBUS_CSI2_4_LANE; 
        break;
    }
    switch(tx->vc_ch) {
    case 0: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_0; break;
    case 1: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_1; break;
    case 2: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_2; break;
    case 3: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_3; break;
    }
    if(tx->continous_clock) {
        cfg->flags |= V4L2_MBUS_CSI2_CONTINUOUS_CLOCK;
    }        
    else {
        cfg->flags |= V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;
    }
    return 0;
}
/**
 * @s_mbus_config: set a certain mediabus configuration. 
 *
 * command example. 
 *  v4l2-ctl -d  /dev/v4l-subdev7 --s-mbus '4 3'
 *
 *  v4l2-ctl  --help-mbus                                                        
 *
 *      mbus options:
 *       --g-mbus              Print the mbus_config
 *       --s-mbus mbus_config          set mbus_config
 *
 *       mbus_config is defined as
 *             type flags
 *
 *      where the fields are
 *         type    = 0:Parallel, 1:BT656,.. 4:CSI2. We support only CSI2! 
 *         flags on CSI2   = [9:8]:CLOCK, [7:4]:VC, [3..0]:LANE
 *         for 4CH, use 0x10F(=271)
 *         for 2CH, use 0x103(=259)
 *         for 1CH, use 0x101(=257)
 *   for example:
 *     --s-mbus '4 1'   for 1lane
 *     --s-mbus '4 3'   for 2lane
 *     --s-mbus '4 15'  for 4lane
 *
 *
 *   // On Serial flags
 *   // How many lanes the client can use
 *   #define V4L2_MBUS_CSI2_1_LANE           (1 << 0)
 *   #define V4L2_MBUS_CSI2_2_LANE           (1 << 1)
 *   #define V4L2_MBUS_CSI2_3_LANE           (1 << 2)
 *   #define V4L2_MBUS_CSI2_4_LANE           (1 << 3)
 *   // On which channels it can send video data
 *   #define V4L2_MBUS_CSI2_CHANNEL_0        (1 << 4)
 *   #define V4L2_MBUS_CSI2_CHANNEL_1        (1 << 5)
 *   #define V4L2_MBUS_CSI2_CHANNEL_2        (1 << 6)
 *   #define V4L2_MBUS_CSI2_CHANNEL_3        (1 << 7)
 *   // Does it support only continuous or also non-continuous clock mode
 *   #define V4L2_MBUS_CSI2_CONTINUOUS_CLOCK     (1 << 8)
 *   #define V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK  (1 << 9)
 */ 
static int tw8842_csi2_s_mbus_config(struct v4l2_subdev *sd,const struct v4l2_mbus_config *cfg)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);

    if(cfg->type != V4L2_MBUS_CSI2_DPHY) {
        bk_pr_err("%s wrong cfg->type:%d. Need %d\n", __func__, cfg->type, V4L2_MBUS_CSI2_DPHY);
        return 0;
    }

    bk_pr_debug("%s cfg->type:%d cfg->flags:0x%x\n", __func__, cfg->type, cfg->flags);

    if(cfg->flags & V4L2_MBUS_CSI2_LANES) {
        if     (cfg->flags & V4L2_MBUS_CSI2_4_LANE)  tx->lane = 4;
        else if(cfg->flags & V4L2_MBUS_CSI2_3_LANE)  tx->lane = 3;
        else if(cfg->flags & V4L2_MBUS_CSI2_2_LANE)  tx->lane = 2;
        else if(cfg->flags & V4L2_MBUS_CSI2_1_LANE)  tx->lane = 1;
        else {   /* do not change tx->lane */    }
    }
    if(cfg->flags & V4L2_MBUS_CSI2_CHANNELS) {
        /* select only 1 channel for tw8842 */
        if     (cfg->flags & V4L2_MBUS_CSI2_CHANNEL_0)  tx->vc_ch = 0;
        else if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_1)  tx->vc_ch = 1;
        else if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_2)  tx->vc_ch = 2;
        else if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_3)  tx->vc_ch = 3;
        else {   /* do not change tx->vc_ch */ }    
    }
    if(cfg->flags & 0x300) {
        if(cfg->flags & V4L2_MBUS_CSI2_CONTINUOUS_CLOCK) {
            tx->continous_clock = 1;
            bk_pr_debug("Warning. %s select continous clock....\n", __func__);
        }            
        else {
            tx->continous_clock = 0;
        }            
    }
    
    return 0;
}

static const struct v4l2_subdev_video_ops tw8842_csi2_video_ops = {
    .s_routing = tw8842_csi2_s_routing,
    .g_routing = tw8842_csi2_g_routing,
    .g_std = tw8842_csi2_g_std,
    .s_stream = tw8842_csi2_s_stream,
    .g_frame_interval = tw8842_csi2_g_frame_interval,
    .s_frame_interval = tw8842_csi2_s_frame_interval,
    .g_mbus_config = tw8842_csi2_g_mbus_config,
    .s_mbus_config = tw8842_csi2_s_mbus_config,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 */
 
/**
 * @see enum_mbus_code
 * 
 *
 * MEDIA_BUS_FMT_RGB888_1X24 is mapping to BGRA.
 * MEDIA_BUS_FMT_UYVY8_1X16 is mapping to UYVY.
 *
 * HW can support MEDIA_BUS_FMT_UYVY8_2X8, but I don't have the table.
 */
static int tw8842_csi2_enum_mbus_code(struct v4l2_subdev *sd,
            struct v4l2_subdev_pad_config *cfg,
            struct v4l2_subdev_mbus_code_enum *code)
{
    bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
        __func__, code->pad, code->index, code->code, code->which);

    if(code->index == 0)
        code->code = MEDIA_BUS_FMT_RGB888_1X24;
    else if(code->index == 1)
        code->code = MEDIA_BUS_FMT_UYVY8_1X16;
    //else if(code->index == 2)
    //    code->code = MEDIA_BUS_FMT_UYVY8_2X8;
    else
        return -EINVAL;

    return 0;
}


/**
 * @see get_fmt
 *
 * command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 tx':6"
 */
static int tw8842_csi2_get_format(struct v4l2_subdev *sd,
            struct v4l2_subdev_pad_config *cfg,
            struct v4l2_subdev_format *sdformat)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tx->state;
    struct v4l2_mbus_framefmt *mbusformat;

    pr_debug("%s %s pad:%d\n",
            __func__,
            sdformat->which ? "Active":"Try",
            sdformat->pad);

    if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
        mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
        sdformat->format = *mbusformat;
        return 0;
    }         

    if (sdformat->pad != TW8842_CSI2_SOURCE) {
        //bk_pr_debug("Debug %s invalid pad %d\n",__func__, sdformat->pad);
        return -EINVAL;
    }        

    mutex_lock(&state->mutex);
    sdformat->format = tx->format;
    mutex_unlock(&state->mutex);

    tw8842_print_format(__func__,&sdformat->format);

    return 0;
}

/**
 * @see set_fmt
 *
 * command
 *  media-ctl -V "'tw8842 4-0044 tx':6 [fmt:UYVY8_1X16/1280x720 field:none]"
 */
static int tw8842_csi2_set_format(struct v4l2_subdev *sd,
                   struct v4l2_subdev_pad_config *cfg,
                   struct v4l2_subdev_format *sdformat)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);
    struct tw8842_state *state = tx->state;
    struct v4l2_mbus_framefmt *mbusformat;
    int ret = 0;

    if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
        pr_debug("%s try_fmt %dx%d code:0x%x\n",
            __func__,
            cfg->try_fmt.width, cfg->try_fmt.height,
            cfg->try_fmt.code);
    else
        pr_debug("%s %s pad:%d %dx%d code:0x%x field:0x%x\n",
            __func__,
            sdformat->which ? "Active":"Try",
            sdformat->pad,
            sdformat->format.width, sdformat->format.height,
            sdformat->format.code, sdformat->format.field);

    if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
        mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
        sdformat->format = *mbusformat;
        return 0;
    }

    if (sdformat->pad != TW8842_CSI2_SOURCE) {
        //bk_pr_debug("Debug %s invalid pad %d\n",__func__, sdformat->pad);
        return -EINVAL;
    }        

    if(sdformat->format.width != tx->format.width
    || sdformat->format.height != tx->format.height
    || sdformat->format.code != tx->format.code
    || sdformat->format.field != tx->format.field) {
        bk_pr_err("%s BUG? %dx%d %d %x ->%dx%d %d %x", __func__,
            tx->format.width,tx->format.height,
            tx->format.field, tx->format.code,
            sdformat->format.width,sdformat->format.height,
            sdformat->format.field, sdformat->format.code);
    }

    /* update */    
    tx->format = sdformat->format;            
    
    mutex_lock(&state->mutex);

    if(tx->input == TW8842_CSI2_AFE_SINK) {
        /* BKFYI. On AFE use --set-standard */
        bk_pr_debug("%s AFE %dx%d%s\n",__func__,
            sdformat->format.width, sdformat->format.height,
            sdformat->format.field==1 ? "P":"I");
        
        ret = tw8842_mipi_update_afe(state);
        if(ret) {
            bk_pr_debug("Err %s failed tw8842_mipi_update_afe()\n",__func__);
        }            
    }
    else {        
        tw8842_print_dtv_info("Note:", state,&tx->format,&tx->timings,&tx->fi);

        ret = tw8842_mipi_update_dtv(state);
        if(ret) {
            bk_pr_debug("Err %s failed tw8842_mipi_update_dtv()\n",__func__);
        }            
    }
    //BKFYI Do not use tw8842_mipi_pll_reset(). It generates SOT error.
    //ret = tw8842_mipi_pll_reset(state);
    //if(ret)
    //    bk_pr_debug("Err %s failed tw8842_mipi_pll_reset()\n",__func__);
                
    tw8842_mipi_power(state, 1);            
    ret = tw8842_mipi_check(state, &sdformat->format);
    if(state->mipi_power == 0)
        tw8842_mipi_power(state, 0);            
    if(ret) {
        bk_pr_debug("Err %s failed tw8842_mipi_check()\n",__func__);
    }    

    
    if(tx->input == TW8842_CSI2_AFE_SINK) {
        ret = tw8842_csi2_set_pixelrate(sd, 13500000); /* fixed */
    }
    else {    
        ret = tw8842_csi2_set_pixelrate(sd, tx->timings.bt.pixelclock);
    }
    
    mutex_unlock(&state->mutex);

    return ret;
}

/* for rcsi2_get_active_lanes() */
static int tw8842_csi2_get_mbus_config(struct v4l2_subdev *sd,
    unsigned int pad, struct v4l2_mbus_config *cfg)
{
    struct tw8842_csi2 *tx = tw8842_sd_to_csi2(sd);

    cfg->type  = V4L2_MBUS_CSI2_DPHY;
                 
    /* make rcsi2_get_active_lanes() happy! */                 
    switch(tx->lane) {
    case 1: cfg->flags = V4L2_MBUS_CSI2_1_LANE; break;
    case 2: cfg->flags = V4L2_MBUS_CSI2_2_LANE; break;
    case 3: cfg->flags = V4L2_MBUS_CSI2_3_LANE; break;
    case 4: cfg->flags = V4L2_MBUS_CSI2_4_LANE; break;
    }
    switch(tx->vc_ch) {
    case 0: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_0; break;
    case 1: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_1; break;
    case 2: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_2; break;
    case 3: cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_3; break;
    }
    if(tx->continous_clock)
        cfg->flags |= V4L2_MBUS_CSI2_CONTINUOUS_CLOCK;     
    else
        cfg->flags |= V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;

    return 0;
}

static const struct v4l2_subdev_pad_ops tw8842_csi2_pad_ops = {
    .enum_mbus_code = tw8842_csi2_enum_mbus_code,
    .get_fmt = tw8842_csi2_get_format,
    .set_fmt = tw8842_csi2_set_format,    
    .get_mbus_config = tw8842_csi2_get_mbus_config,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */

static const struct v4l2_subdev_ops tw8842_csi2_ops = {
    .core = &tw8842_csi2_core_ops,
    .video = &tw8842_csi2_video_ops,
    .pad = &tw8842_csi2_pad_ops,
};

/* -----------------------------------------------------------------------------
 * Subdev module and controls
 */

/**
 * send pixelrate to rcar_csi2
 */
int tw8842_csi2_set_pixelrate(struct v4l2_subdev *sd, s64 rate)
{
    struct v4l2_ctrl *ctrl;

    pr_debug("%s rate:%lld\n", __func__,rate);

    ctrl = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_PIXEL_RATE);
    if (!ctrl)
        return -EINVAL;

    return v4l2_ctrl_s_ctrl_int64(ctrl, rate);
}

static int tw8842_csi2_s_ctrl(struct v4l2_ctrl *ctrl)
{
    switch (ctrl->id) {
    case V4L2_CID_PIXEL_RATE:
        return 0;
    default:
        return -EINVAL;
    }
}

static const struct v4l2_ctrl_ops tw8842_csi2_ctrl_ops = {
    .s_ctrl = tw8842_csi2_s_ctrl,
};

static int tw8842_csi2_init_controls(struct tw8842_csi2 *tx)
{
    v4l2_ctrl_handler_init(&tx->ctrl_hdl, 1);

    v4l2_ctrl_new_std(&tx->ctrl_hdl, &tw8842_csi2_ctrl_ops,
              V4L2_CID_PIXEL_RATE, 1, INT_MAX, 1, 1);

    tx->sd.ctrl_handler = &tx->ctrl_hdl;
    if (tx->ctrl_hdl.error) {
        v4l2_ctrl_handler_free(&tx->ctrl_hdl);
        return tx->ctrl_hdl.error;
    }
    return v4l2_ctrl_handler_setup(&tx->ctrl_hdl);
}

int tw8842_csi2_init(struct tw8842_state *state, struct tw8842_csi2 *tx)
{
    struct device_node *ep;
    int ret;

    pr_debug("In tw8842_csi2_init\n");

    tx->state = state;
    tx->input = TW8842_CSI2_DTVB_SINK; /* default BKTODO: Move to DeviceTree */
    
    ep = state->endpoints[TW8842_PORT_CSI2];
    if (!ep) {
        tw_err(state, "No endpoint found for %s\n", "tx");
        return -ENODEV;
    }

    tw8842_subdev_init(&tx->sd, state, &tw8842_csi2_ops,
                MEDIA_ENT_F_UNKNOWN, "tx");
    pr_err("%s %s\n",__func__, tx->sd.name); 

    /* Ensure that matching is based upon the endpoint fwnodes */
    tx->sd.fwnode = of_fwnode_handle(ep);

    /* Register internal ops for incremental subdev registration */
    tx->sd.internal_ops = &tw8842_csi2_internal_ops;

    tx->pads[TW8842_CSI2_AFE_SINK].flags = MEDIA_PAD_FL_SINK;
    tx->pads[TW8842_CSI2_MIPIRX_SINK].flags = MEDIA_PAD_FL_SINK;
    tx->pads[TW8842_CSI2_DTVA_SINK].flags = MEDIA_PAD_FL_SINK;
    tx->pads[TW8842_CSI2_DTVB_SINK].flags = MEDIA_PAD_FL_SINK;
    tx->pads[TW8842_CSI2_LVDSRX1_SINK].flags = MEDIA_PAD_FL_SINK;
    tx->pads[TW8842_CSI2_LVDSRX2_SINK].flags = MEDIA_PAD_FL_SINK;
    tx->pads[TW8842_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;

    ret = media_entity_pads_init(&tx->sd.entity, 
            TW8842_CSI2_NR_PADS, tx->pads);
    if (ret) {
        pr_err("TX media_entity_pads_init\n");
        return ret;
    }
    ret = tw8842_csi2_init_controls(tx);
    if (ret) {
        pr_err("TX tw8842_csi2_init_controls\n");
        goto err_free_media;
    }
    ret = v4l2_async_register_subdev(&tx->sd);
    if (ret) {
        pr_err("TX v4l2_async_register_subdev\n");
        goto err_free_ctrl;
    }
    return 0;

err_free_ctrl:
    v4l2_ctrl_handler_free(&tx->ctrl_hdl);
err_free_media:
    media_entity_cleanup(&tx->sd.entity);

    return ret;
}

void tw8842_csi2_cleanup(struct tw8842_csi2 *tx)
{
    v4l2_async_unregister_subdev(&tx->sd);
    media_entity_cleanup(&tx->sd.entity);
    v4l2_ctrl_handler_free(&tx->ctrl_hdl);
}



