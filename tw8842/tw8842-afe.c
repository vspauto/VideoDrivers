/*
 * Driver for Renesas TW8842 2 channel analog front end (AFE) receiver
 *
 * Copyright (C) 2018-2019 Renesas Electronics Corp.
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

#include <linux/delay.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/v4l2-dv-timings.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-dv-timings.h>
#include <media/v4l2-ioctl.h>
#include "tw8842.h"


//#ifdef CONFIG_BK_PR_ERR_MESSAGE
	#define	bk_pr_err(fmt,args...) pr_err(fmt,##args)
	#define	bk_pr_debug(fmt,args...) pr_debug(fmt,##args)	
//#else
//	#define	bk_pr_err(fmt,args...)
//	#define	bk_pr_debug(fmt,args...)
//#endif


#define TW8842_AFE_STATUS_REG	0x01
	#define TW8842_AFE_STATUS_VDLOSS	0x80	/*Video Loss */
	#define TW8842_AFE_STATUS_FIELD		0x10	/*EVEN Field*/
	#define TW8842_AFE_STATUS_DET50		0x01	/*50Hz source*/
	#define TW8842_AFE_STATUS_LOCK		0x68	/*[6]HLOCK [5]SLOCK 3[VLOCK]*/
	#define TW8842_AFE_STATUS_NOSIGNAL_MASK (TW8842_AFE_STATUS_VDLOSS | TW8842_AFE_STATUS_LOCK)

#define TW8842_AFE_STD_REG	0x1C
	#define TW8842_AFE_STD_NTSC     0x00
	#define TW8842_AFE_STD_PAL      0x10
	#define TW8842_AFE_STD_SECAM    0x20
	#define TW8842_AFE_STD_NTSC4    0x30
	#define TW8842_AFE_STD_PAL_M    0x40 
	#define TW8842_AFE_STD_PAL_CN   0x50 
	#define TW8842_AFE_STD_PAL_60   0x60 
	#define TW8842_AFE_STD_INVALID  0x70
	#define TW8842_AFE_STD_MASK  	0x70
	#define TW8842_AFE_STD_SET_AUTO 7

#define TW8842_AFE_MAC_DETEC_REG 0x13	
	
/**
 * read Decoder status
 *
 * @param
 *  signal. If NULL, skip operation.
 *          If invalid signal, return V4L2_IN_ST_NO_SIGNAL.
 *          If valid signal, return 0.
 *  std.    If NULL, skip operation.
 *          return V4L2_STD_NTSC, V4L2_STD_PAL or V4L2_STD_UNKNOWN.
 *
 * R101[7]      VDLoss
 * R101[6]      HLokc
 * R101[5]      SLock
 * R101[3]      VLock
 *
 * R11C[7]      1=Detection in progress
 * R11C[6:4]    0=NTSC(M) 1=PAL 2=SECAM 3=NTSC4.43
 *              4=PAL(M)  5=PAL(CN) 6=PAL60 7=N/A
 *
 * R130[7] SECAM_ID detection Fail.
 * R130[6] PAL_ID detection Fail.
 * R130[5] SDC_Frequency detection Fail.
 */
static int tw8842_afe_status(struct tw8842_afe *afe, u32 *signal, v4l2_std_id *std)
{
    struct tw8842_state *state = tw8842_afe_to_state(afe);
    struct i2c_client *client = state->client;
    volatile u8 bTemp;
    volatile u8 bTemp1;
    int count,i;
    
    if(state->is_dummy) {
        if(signal) {
            *signal = 0;
        }            
	    if (std) {
            *std = V4L2_STD_NTSC;
        }            
        return 0;
    }

	WriteTW8842(client, 0xFF, 1);
    ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&bTemp);
    if(signal) {
        *signal = 0;
        if((bTemp & TW8842_AFE_STATUS_NOSIGNAL_MASK) 
          != TW8842_AFE_STATUS_LOCK) {
			*signal = V4L2_IN_ST_NO_SIGNAL;
			pr_debug("%s NO_SIGNAL\n",__func__);
		}
    }
	if (!std)
		return 0;

    /* wait---max 100ms */
    count=0;
    for(i=0; i < 1000; i++) {
        ReadTW8842(client, TW8842_AFE_STD_REG, (u8 *)&bTemp);
        if((bTemp & 0x80) ==0) {
            ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&bTemp1);
            if(bTemp1 & 0x40) {
                ReadTW8842(client, TW8842_AFE_MAC_DETEC_REG, (u8 *)&bTemp1);
                if((bTemp1 & 0xE0)==0) {
                    if(count > 4) {
                        /* found stable STD */
                        break;
                    }
                    count++;
                }
            } 
        }
        usleep_range(100,200);
    }

    bTemp &= TW8842_AFE_STD_MASK;
    if(bTemp == TW8842_AFE_STD_PAL 
    || bTemp == TW8842_AFE_STD_SECAM 
    || bTemp == TW8842_AFE_STD_PAL_CN) {
        pr_debug("%s PAL\n",__func__);
        *std = V4L2_STD_PAL;
    }
    else if(bTemp == TW8842_AFE_STD_INVALID) {
        pr_err("Err %s InvalidSTD\n",__func__);         
        *std = V4L2_STD_UNKNOWN;
    } else {
        pr_debug("%s NTSC\n",__func__);
        *std = V4L2_STD_NTSC;
    }

    return 0;
}

/**
 * wait field to support the field order.
 *
 * R101[4] Field
 *
 * BKNote: Co-work with a patch on rcar_csi2_s_stream()
 */
#if 1 
//static 
void tw8842_wait_afe_field(struct tw8842_state *state, int f)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;

    if(state->is_dummy) {
		return;
    }		

	WriteTW8842(client, 0xFF, 1);
	if(f) {
		while(1) {
        	ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & TW8842_AFE_STATUS_VDLOSS)
				return;
			if((tmp & TW8842_AFE_STATUS_FIELD) ==0)
				break;			
		}
		while(1) {
        	ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & TW8842_AFE_STATUS_VDLOSS)
				return;
			if(tmp & TW8842_AFE_STATUS_FIELD)
				break;			
		}
	}
	else {
		while(1) {
        	ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & TW8842_AFE_STATUS_VDLOSS)
				return;
			if(tmp & TW8842_AFE_STATUS_FIELD)
				break;			
		}
		while(1) {
        	ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & TW8842_AFE_STATUS_VDLOSS)
				return;
			if((tmp & TW8842_AFE_STATUS_FIELD) ==0)
				break;			
		}
	}
}
#endif

/**
 * print field
 *
 * BKNote: Do not use this function on the release version.
 *         If you add printk(), it can hurt the delay logic! 
 */
#if 0
static void tw8842_print_afe_field(struct tw8842_state *state)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

    if(state->is_dummy ==0) {
        return;
    }    
	WriteTW8842(client, 0xFF, 1);
    ReadTW8842(client, 0x01, &bTemp);
	bk_pr_debug("Field:%d\n",bTemp & 0x10 ? 1:0);        
}
#endif


/**
 * set Decoder input register
 *
 * R102[3:0]
 *  for single-ended input
 *      0:YIN0 1=YIN1 2=YIN2 3=YIN3 4=YIN4 5=YIN5
 *  for differential input
 *      8=YIN0+/1 9=YIN2+/1 10=UIN4+/1
 *
 * RAA278842 EVB has CVBS1 and CVBS2
 *  Remove J1 for single-ended input.
 */
static int tw8842_afe_s_input(struct tw8842_afe *afe, unsigned int input)
{
    struct tw8842_state *state = tw8842_afe_to_state(afe);
    struct i2c_client *client = state->client;
    u8 tmp;
    u8 ysel;

	if(state->is_dummy) {
		return 0;
	}

#ifdef TW8842_DIFFERENTIAL_INPUT
    ysel = input+8;	/* 8,9,a,b */
#else    
    ysel = input*2;	/* 0,2,4,6 */
#endif
	WriteTW8842(client, 0xFF, 1);
    ReadTW8842(client, 0x02, &tmp);
    tmp &= 0xF0;
    tmp |= (ysel & 0x0F);
    WriteTW8842(client, 0x02, tmp);
    return 0;
}

/**
 *
 */
static int tw8842_afe_g_pixelaspect(struct v4l2_subdev *sd,
				     struct v4l2_fract *aspect)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);

	if (afe->curr_norm & V4L2_STD_525_60) {
		aspect->numerator = 11;
		aspect->denominator = 10;
	} else {
		aspect->numerator = 54;
		aspect->denominator = 59;
	}

	return 0;
}

/* -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 */

/** 
 * Set Decoder routing
 *
 * command
 *  v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
 *  v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
 *
 */
static int tw8842_afe_s_routing(struct v4l2_subdev *sd,
		u32 input, u32 output, u32 config)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
    int ret = 0;

	pr_debug("%s: input %d\n", __func__, input);

	mutex_lock(&state->mutex);
    
    if(input > TW8842_AFE_AIN1_SINK) {
        pr_err("%s input %d too big\n",__func__,input);
        input = 0;
    }

    if(afe->csi2_input != input) {
        afe->csi2_input = input;
        if(afe->streaming == true)
            bk_pr_debug("Err %s afe->streaming was ON\n",__func__);
        afe->streaming = false;
        afe->curr_norm = V4L2_STD_NTSC;

        ret = tw8842_afe_s_input(afe, afe->csi2_input);
    }

	mutex_unlock(&state->mutex);

	return ret;
}

/**
 * Get Decoder routing
 *
 * command
 *  v4l2-ctl -d  /dev/v4l-subdev1 --g-routing
 */
static int tw8842_afe_g_routing(struct v4l2_subdev *sd,
		u32 *input, u32 *output, u32 *config)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);

	if(input==0
    || output==0
    || config==0) {
		pr_err("Err %s: NULL parameter\n", __func__);
		return -EINVAL;
	}
	*input = afe->csi2_input;
	*output = TW8842_AFE_CSI2_SOURCE;
	*config = 1;

	return 0;
}

/**
 * get Decoder Standard
 *
 * command
 *  v4l2-ctl -d /dev/v4l-subdev1 --get-standard
 *
 * NTSC
 *  Video Standard = 0x0000b000
 *       NTSC-M/M-JP/M-KR
 * PAL
 *  Video Standard = 0x000000ff
 *       PAL-B/B1/G/H/I/D/D1/K
 */
static int tw8842_afe_g_std(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);

	*norm = afe->curr_norm;

	bk_pr_debug("%s norm:%x %s\n", __func__,
		(unsigned int)afe->curr_norm, 
		afe->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");

	return 0;
}
/**
 * Set Decoder Standard
 *
 * command
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
 *
 * NTSC
 *  Standard set to 0000b000
 * PAL
 *  Standard set to 000000ff
 */
static int tw8842_afe_s_std(struct v4l2_subdev *sd, v4l2_std_id std)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
	struct tw8842_csi2 *tx = &state->tx;

	bk_pr_debug("%s std:%x %s\n", __func__,
		(unsigned int)std, 
		std & V4L2_STD_525_60 ? "60Hz":"50Hz");

	mutex_lock(&state->mutex);
	afe->curr_norm = std;
	
	/* make CSI2 happy */
	if(std & V4L2_STD_625_50) {
    	afe->format.height = 576;
    	afe->fi.interval.denominator = 2500;
    }    	
	else {
    	afe->format.height = 480;
    	afe->fi.interval.denominator = 3000;
    }    	

    tx->format  = afe->format;
    tx->format.code = MEDIA_BUS_FMT_UYVY8_2X8; //or MEDIA_BUS_FMT_UYVY8_1X16;
    tw8842_print_format("propagate afe format",&tx->format);

	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * Query Decoder standard
 *  Valid on Non-Streaming status
 *
 * command
 *  v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard
 *
 * NTSC
 *  Video Standard = 0x0000b000
 *       NTSC-M/M-JP/M-KR
 * PAL
 *  Video Standard = 0x000000ff
 *       PAL-B/B1/G/H/I/D/D1/K
 * 
 * BKNote: Do not update afe->curr_norm
 */
static int tw8842_afe_querystd(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
	int ret;

	mutex_lock(&state->mutex);

	if (afe->streaming) {
		ret = -EBUSY;
		goto unlock;
	}
	if(state->is_dummy) {
		*std = afe->curr_norm;
		ret = 0;
		goto unlock;
	}

	/* Read standard from HW */
	ret = tw8842_afe_status(afe, NULL, std);

unlock:
	mutex_unlock(&state->mutex);

	return ret;
}

/**
 *
 */
static int tw8842_afe_g_tvnorms(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	*norm = V4L2_STD_ALL;

	return 0;
}

/**
 *
 */
static int tw8842_afe_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
	int ret;

	if(state->is_dummy) {
		*status = 0;
		return 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8842_afe_status(afe, status, NULL);
	mutex_unlock(&state->mutex);
	return ret;
}


/**
 * set stream
 *
 */
static int tw8842_afe_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
	struct i2c_client *client = state->client;
	volatile u8 bTemp;
	//int ret;
    
	bk_pr_debug("%s enable:%d\n",__func__, enable);

	mutex_lock(&state->mutex);

	afe->streaming = enable;
#if 0 //OLD	
	if(enable)
		tw8842_wait_afe_field(state, 1);

	ret=tw8842_mipi_power(state, enable);
	
	if(enable) {
	    tw8842_wait_1_frame(state, &afe->fi); 
		ret = tw8842_mipi_check_MipiOn(state);
		if(ret) {
			pr_err("ERROR on %s MIPI_ON failed\n",__func__);
			mutex_unlock(&state->mutex);
			return -1;
		}
		//BKNote: Do not add prink on the release version
		//tw8842_print_afe_field(state);
	}
#endif
#if 1 //NEW
    if(enable) {
		if(state->mipi_power == 0)
			pr_err("%s Err state->mipi_power was 0\n",__func__);

		//--- wait_field(state, state->afe_field);
		if(state->is_dummy ==0) {
		    WriteTW8842(client, 0xFF, 1);
		    ReadTW8842(client, TW8842_AFE_STATUS_REG, (u8 *)&bTemp);		    
			bk_pr_debug("Field:?:%d\n",/*state->afe-> _field,*/ bTemp & 0x10 ? 1:0);
		}
    }
#endif

	mutex_unlock(&state->mutex);

	return 0;
}

static const struct v4l2_subdev_video_ops tw8842_afe_video_ops = {
	.s_routing = tw8842_afe_s_routing,
	.g_routing = tw8842_afe_g_routing,
	.g_std = tw8842_afe_g_std,
	.s_std = tw8842_afe_s_std,
	.querystd = tw8842_afe_querystd,
	.g_tvnorms = tw8842_afe_g_tvnorms,
	.g_input_status = tw8842_afe_g_input_status,
	.s_stream = tw8842_afe_s_stream,
	.g_pixelaspect = tw8842_afe_g_pixelaspect,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 */

/**
 *
 */
static int tw8842_afe_enum_mbus_code(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_mbus_code_enum *code)
{
	if(code->index == 0)
		code->code = MEDIA_BUS_FMT_UYVY8_2X8;
	else if(code->index == 1)
		code->code = MEDIA_BUS_FMT_UYVY8_1X16;
	else
		return -EINVAL;
	return 0;
}

/**
 * command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 afe':2"
 *      [fmt:UYVY8_2X8/720x480 field:interlaced colorspace:smpte170m]
 *
 * BKNote: Do not update afe->curr_norm, afe->format.
 */
static int tw8842_afe_get_format(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_format *sdformat)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct v4l2_mbus_framefmt *mbusformat;

	pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);

    if (sdformat->pad != TW8842_AFE_CSI2_SOURCE) {
		return -EINVAL;
    }
	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 

    sdformat->format = afe->format;

	return 0;
}

/**
 * command
 *  media-ctl -V "'tw8842 4-0044 afe':2 [fmt:UYVY8_2X8/720x480 field:interlaced]"
 *
 * BKNote: use 
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
 */
static int tw8842_afe_set_format(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_format *sdformat)
{
	struct tw8842_afe *afe = tw8842_sd_to_afe(sd);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
	struct tw8842_csi2 *tx = &state->tx;
	struct v4l2_mbus_framefmt *mbusformat;
	char s_Code[20];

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

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		*mbusformat = sdformat->format;
		return 0;
	}
	if (sdformat->pad != TW8842_AFE_CSI2_SOURCE) {
		return -EINVAL;
    }

    afe->format = sdformat->format;
    if(afe->format.width != 720) {
        bk_pr_debug("Err %s invalid width %d\n",__func__,afe->format.width);
    }
    if(afe->format.height != 480 && afe->format.height != 576) {
        bk_pr_debug("Err %s invalid height %d\n",__func__,afe->format.height);
    }
    if(afe->format.field == V4L2_FIELD_NONE) {
        bk_pr_debug("Err %s invalid field %d\n",__func__,afe->format.field);
    }
    if(afe->format.code != MEDIA_BUS_FMT_UYVY8_2X8
    && afe->format.code != MEDIA_BUS_FMT_UYVY8_1X16) {
        tw8842_convert_code_to_str(afe->format.code, s_Code);
        bk_pr_debug("Err %s invalid code %s\n",__func__,s_Code);
    }

    if(sdformat->format.height==576) {
        afe->curr_norm = V4L2_STD_PAL; 
        afe->fi.interval.denominator = 2500;
    }
    else {
		afe->curr_norm = V4L2_STD_NTSC;
		afe->fi.interval.denominator = 3000;
    }
    
    /* make CSI2 happy */
    tx->format  = afe->format;
    tx->format.code = afe->format.code; // MEDIA_BUS_FMT_UYVY8_2X8; //or MEDIA_BUS_FMT_UYVY8_1X16;
    tx->fi      = afe->fi; 
    tw8842_print_format("propagate afe format,fi",&tx->format);

	return 0;
}



static const struct v4l2_subdev_pad_ops tw8842_afe_pad_ops = {
	.enum_mbus_code = tw8842_afe_enum_mbus_code,
	.get_fmt = tw8842_afe_get_format,
	.set_fmt = tw8842_afe_set_format,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */

static const struct v4l2_subdev_ops tw8842_afe_ops = {
	.video = &tw8842_afe_video_ops,
	.pad = &tw8842_afe_pad_ops,
};

/* -----------------------------------------------------------------------------
 * Controls
 */

static const char * const afe_ctrl_frp_menu[] = {
	"Disabled",
	"Solid Blue",
	"Solid Black"
};

/* Contrast Control */
#define TW8842_IA_CONTRAST_Y    0x11    /* Contrast REG111 */
#define TW8842_IA_CON_MIN	    0       /* Minimum contrast */
#define TW8842_IA_CON_DEF	    128     /* Default */
#define TW8842_IA_CON_MAX	    255     /* Maximum contrast */

/* Saturation Control */
#define TW8842_IA_CONTRAST_CB   0x13    /* Saturation Cb REG113 */
#define TW8842_IA_CONTRAST_CR   0x14    /* Saturation Cr REG114 */
#define TW8842_IA_SAT_MIN       0       /* Minimum saturation */
#define TW8842_IA_SAT_DEF       128     /* Default */
#define TW8842_IA_SAT_MAX       255     /* Maximum saturation */

/* Brightness Control */
#define TW8842_IA_BRIGHTNESS_Y  0x10    /* Brightness REG110 */
#define TW8842_IA_BRI_MIN       -128    /* Luma is -512d */
#define TW8842_IA_BRI_DEF       0       /* Luma is 0 */
#define TW8842_IA_BRI_MAX       127     /* Luma is 508d */

/* Hue Control */
#define TW8842_IA_HUE           0x15    /* Hue REG115 */
#define TW8842_IA_HUE_MIN	    0       /* -90 degree */
#define TW8842_IA_HUE_DEF	    32      /*   0 degree */
#define TW8842_IA_HUE_MAX	    63      /* +90 degree */

/* Sharpness */
#define TW8842_IA_SHARPNESS     0x12  /* Sharpness REG112 */
#define TW8842_IA_SHARP_MIN     0
#define TW8842_IA_SHARP_DEF     1
#define TW8842_IA_SHARP_MAX     15

static int tw8842_afe_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tw8842_afe *afe = tw8842_ctrl_to_afe(ctrl);
	struct tw8842_state *state = tw8842_afe_to_state(afe);
    struct i2c_client *client = state->client;
    u8 tmp;

	if(state->is_dummy) {
		return 0;
	}
	
    switch (ctrl->id) {
    case V4L2_CID_BRIGHTNESS:
		WriteTW8842(client, 0xFF, 1);
        WriteTW8842(client, (u8)TW8842_IA_BRIGHTNESS_Y,ctrl->val);
        break;
    case V4L2_CID_CONTRAST:
		WriteTW8842(client, 0xFF, 1);
        WriteTW8842(client, (u8)TW8842_IA_CONTRAST_Y,ctrl->val);
        break;
    case V4L2_CID_SATURATION:
		WriteTW8842(client, 0xFF, 1);
        WriteTW8842(client, (u8)TW8842_IA_CONTRAST_CB,ctrl->val);
        WriteTW8842(client, (u8)TW8842_IA_CONTRAST_CR,ctrl->val);
        break;
    case V4L2_CID_HUE:
        tmp = ctrl->val;
        							 //convert SW to HW.
        if(tmp==32)       tmp = 32;  //32    =>32
        else if(tmp < 32) tmp += 33; //0..31 =>33..63
        else              tmp -= 33; //33..63=>0..31 
		WriteTW8842(client, 0xFF, 1);
        WriteTW8842(client, (u8)TW8842_IA_HUE, tmp);
        break;
    case V4L2_CID_BLACK_LEVEL:
		WriteTW8842(client, 0xFF, 1);
        ReadTW8842(client, 0x0C, &tmp);
        if(ctrl->val) tmp |= 0x10;
        else            tmp &= ~0x10;
        WriteTW8842(client, 0x0C, tmp);
        break;
    case V4L2_CID_AUTO_WHITE_BALANCE:
		WriteTW8842(client, 0xFF, 1);
        ReadTW8842(client, 0x80, &tmp);
        if(ctrl->val) tmp |= 0x81;
        else    tmp &= ~0x81;
        WriteTW8842(client, 0x80, tmp);
        break;
    case V4L2_CID_SHARPNESS:
		WriteTW8842(client, 0xFF, 1);
        ReadTW8842(client, 0x12, &tmp);
        tmp &= 0xF0;
        tmp |= ctrl->val;
        WriteTW8842(client, 0x12,tmp);
        break;
    case V4L2_CID_TEST_PATTERN:
		WriteTW8842(client, 0xFF, 1);
        ReadTW8842(client, 0x2F, &tmp);
        tmp &= ~0x0A;
        if(ctrl->val==1) tmp |= 0x0A;
        else if(ctrl->val==2) tmp |= 0x08;
        WriteTW8842(client, 0x2F, tmp);
        break;
    case V4L2_CID_DO_WHITE_BALANCE:
    case V4L2_CID_RED_BALANCE:
    case V4L2_CID_BLUE_BALANCE:
    case V4L2_CID_GAMMA:    
    case V4L2_CID_EXPOSURE: 
    case V4L2_CID_AUTOGAIN: 
    case V4L2_CID_GAIN:
    case V4L2_CID_HFLIP:
    case V4L2_CID_VFLIP:
    default:
        pr_debug("%s unknown id:%x\n",__func__,ctrl->id);
        return -EINVAL;
    }

    return 0;
}

static const struct v4l2_ctrl_ops tw8842_afe_ctrl_ops = {
	.s_ctrl = tw8842_afe_s_ctrl,
};

static int tw8842_afe_init_controls(struct tw8842_afe *afe)
{
	struct tw8842_state *state = tw8842_afe_to_state(afe);
    int ret;

	v4l2_ctrl_handler_init(&afe->ctrl_hdl, 5);

	/* Use our mutex for the controls */
	afe->ctrl_hdl.lock = &state->mutex;

    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8842_afe_ctrl_ops,
	    V4L2_CID_BRIGHTNESS, 
        TW8842_IA_BRI_MIN, TW8842_IA_BRI_MAX, 
        1, TW8842_IA_BRI_DEF);
    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8842_afe_ctrl_ops,
        V4L2_CID_CONTRAST, 
        TW8842_IA_CON_MIN, TW8842_IA_CON_MAX, 
        1, TW8842_IA_CON_DEF);
    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8842_afe_ctrl_ops,
        V4L2_CID_SATURATION, 
        TW8842_IA_SAT_MIN, TW8842_IA_SAT_MAX, 
        1, TW8842_IA_SAT_DEF);
    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8842_afe_ctrl_ops,
        V4L2_CID_HUE, 
        TW8842_IA_HUE_MIN, TW8842_IA_HUE_MAX, 
        1, TW8842_IA_HUE_DEF);

	v4l2_ctrl_new_std_menu_items(&afe->ctrl_hdl, &tw8842_afe_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(afe_ctrl_frp_menu) - 1,
				     0, 0, afe_ctrl_frp_menu);

	afe->sd.ctrl_handler = &afe->ctrl_hdl;
	if (afe->ctrl_hdl.error) {
		v4l2_ctrl_handler_free(&afe->ctrl_hdl);
        pr_err("AFE afe->ctrl_hdl.error\n");
		return afe->ctrl_hdl.error;
	}

	ret = v4l2_ctrl_handler_setup(&afe->ctrl_hdl);
    if(ret) {
        pr_err("AFE v4l2_ctrl_handler_setup\n");
    }
    return ret;
}

int tw8842_afe_init(struct tw8842_afe *afe)
{
	struct tw8842_state *state = tw8842_afe_to_state(afe);
	int ret;
	unsigned int i;

	afe->csi2_input = TW8842_AFE_AIN0_SINK;
	afe->streaming = false;
	afe->curr_norm = V4L2_STD_NTSC;
	afe->format.width = 720;
	afe->format.height = 480;
	afe->format.code = MEDIA_BUS_FMT_UYVY8_2X8;
	afe->format.field = V4L2_FIELD_INTERLACED;
    afe->format.colorspace = V4L2_COLORSPACE_SMPTE170M;
    afe->fi.interval.numerator = 100;
	afe->fi.interval.denominator = 3000;
    

	tw8842_subdev_init(&afe->sd, state, &tw8842_afe_ops,
			    MEDIA_ENT_F_ATV_DECODER, "afe");
	pr_err("%s %s\n",__func__, afe->sd.name); 

	/* Identify the first connector found as a default input if set */
	for (i = TW8842_AFE_AIN0_SINK; i <= TW8842_AFE_AIN1_SINK; i++) {
		/* Inputs and ports are 1-indexed to match the data sheet */
		if (state->endpoints[i]) {
			afe->csi2_input = i;
			break;
		}
	}

	tw8842_afe_s_input(afe, afe->csi2_input);
	tw_dbg(state, "AFE Default input set to %d\n", afe->csi2_input);

	/* Entity pads and sinks are 0-indexed to match the pads */
	for (i = TW8842_AFE_AIN0_SINK; i <= TW8842_AFE_AIN1_SINK; i++)
		afe->pads[i].flags = MEDIA_PAD_FL_SINK;
	afe->pads[TW8842_AFE_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&afe->sd.entity, TW8842_AFE_NR_PADS,
			afe->pads);
	if (ret) {
        pr_err("AFE media_entity_pads_init\n");
		return ret;
    }
	ret = tw8842_afe_init_controls(afe);
	if (ret) {
        pr_err("AFE tw8842_afe_init_controls\n");
		goto error;
    }

	pr_debug("In %s success!\n",__func__);

	return 0;

error:
	media_entity_cleanup(&afe->sd.entity);

	return ret;
}

void tw8842_afe_cleanup(struct tw8842_afe *afe)
{
	v4l2_device_unregister_subdev(&afe->sd);
	media_entity_cleanup(&afe->sd.entity);
	v4l2_ctrl_handler_free(&afe->ctrl_hdl);
}


