/*
 * Driver for Renesas TW8846 2 channel analog front end (AFE) receiver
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

#include <linux/delay.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/v4l2-dv-timings.h>

#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-dv-timings.h>
#include <media/v4l2-ioctl.h>

#include "tw8846.h"


#define DEBUG

#ifdef CONFIG_BK_PR_ERR_MESSAGE
	#define	bk_pr_err(fmt,args...) pr_err(fmt,##args)
#else
	#define	bk_pr_err(fmt,args...)
#endif

#define TW8846_AFE_STATUS_REG	0x01
	#define TW8846_AFE_STATUS_VDLOSS	0x80	/*Video Loss */
	#define TW8846_AFE_STATUS_FIELD		0x10	/*EVEN Field*/
	#define TW8846_AFE_STATUS_DET50		0x01	/*50Hz source*/
	#define TW8846_AFE_STATUS_LOCK		0x68	/*[6]HLOCK [5]SLOCK 3[VLOCK]*/
	#define TW8846_AFE_STATUS_NOSIGNAL_MASK (TW8846_AFE_STATUS_VDLOSS | TW8846_AFE_STATUS_LOCK)

#define TW8846_AFE_STD_REG	0x1C
	#define TW8846_AFE_STD_NTSC     0x00
	#define TW8846_AFE_STD_PAL      0x10
	#define TW8846_AFE_STD_SECAM    0x20
	#define TW8846_AFE_STD_NTSC4    0x30
	#define TW8846_AFE_STD_PAL_M    0x40 
	#define TW8846_AFE_STD_PAL_CN   0x50 
	#define TW8846_AFE_STD_PAL_60   0x60 
	#define TW8846_AFE_STD_INVALID  0x70
	#define TW8846_AFE_STD_MASK  	0x70
	#define TW8846_AFE_STD_SET_AUTO 7

static int tw8846_afe_status(struct tw8846_afe *afe, u32 *signal, v4l2_std_id *std)
{
    struct tw8846_state *state = tw8846_afe_to_state(afe);
    struct i2c_client *client = state->client;
    u8 tmp;

    if(state->is_dummy) {
        if(signal)
            *signal = 0;
	    if (std)
            *std = V4L2_STD_NTSC;
        return 0;
    }

	WriteTW88(client, 0xFF, 1);
    tmp = ReadTW88(client, TW8846_AFE_STATUS_REG);
    if(signal) {
        *signal = 0;
        if((tmp & TW8846_AFE_STATUS_NOSIGNAL_MASK) 
          != TW8846_AFE_STATUS_LOCK) {
			*signal = V4L2_IN_ST_NO_SIGNAL;
			pr_debug("%s NO_SIGNAL\n",__func__);
		}
    }
	if (!std)
		return 0;

    tmp = ReadTW88(client, TW8846_AFE_STD_REG);
    tmp &= TW8846_AFE_STD_MASK;
    if(tmp == TW8846_AFE_STD_PAL 
    || tmp == TW8846_AFE_STD_SECAM 
    || tmp == TW8846_AFE_STD_PAL_CN) {
        pr_debug("%s PAL\n",__func__);
        *std = V4L2_STD_PAL;
    }
    else if(tmp == TW8846_AFE_STD_INVALID) {
        pr_err("%s InvalidSTD\n",__func__);         
        *std = V4L2_STD_UNKNOWN;
    } else {
        pr_debug("%s NTSC\n",__func__);
        *std = V4L2_STD_NTSC;
    }

    return 0;
}

static int tw8846_afe_s_input(struct tw8846_afe *afe, unsigned int input)
{
    struct tw8846_state *state = tw8846_afe_to_state(afe);
    struct i2c_client *client = state->client;
    u8 tmp;
    u8 ysel;

    if(state->is_dummy)
        return 0;

#ifdef TW8846_DIFFERENTIAL_INPUT
    ysel = input+8;	/* 8,9,a,b */
#else    
    ysel = input*2;	/* 0,2,4,6 */
#endif
	WriteTW88(client, 0xFF, 1);
    tmp = ReadTW88(client, 0x02) & 0xF0;
    tmp |= (ysel & 0x0F);
    WriteTW88(client, 0x02, tmp);
    return 0;
}

static int tw8846_afe_g_pixelaspect(struct v4l2_subdev *sd,
				     struct v4l2_fract *aspect)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);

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

static int tw8846_afe_s_routing(struct v4l2_subdev *sd,
		u32 input, u32 output, u32 config)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
    int ret = 0;

	pr_debug("%s: input %d\n", __func__, input);

	mutex_lock(&state->mutex);
    
    if(input > TW8846_AFE_AIN1_SINK) {
        pr_err("%s input %d too big\n",__func__,input);
        input = 0;
    }

    if(afe->csi2_input != input) {
        afe->csi2_input = input;
        if(afe->streaming != false)
            pr_err("%s afe->streaming was ON\n",__func__);
        afe->streaming = false;
        afe->curr_norm = V4L2_STD_NTSC;

        ret = tw8846_afe_s_input(afe, afe->csi2_input);
    }

	mutex_unlock(&state->mutex);

	return ret;
}

static int tw8846_afe_g_routing(struct v4l2_subdev *sd,
		u32 *input, u32 *output, u32 *config)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);

	if(input==0
    || output==0
    || config==0) {
		pr_err("%s: FAIL\n", __func__);
		return -EINVAL;
	}
	*input = afe->csi2_input;
	*output = TW8846_AFE_CSI2_SOURCE;
	*config = 1;

	return 0;
}

static int tw8846_afe_g_std(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);

	*norm = afe->curr_norm;

	bk_pr_err("BK %s norm:%x %s\n", __func__,(unsigned int)afe->curr_norm, afe->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");

	return 0;
}

static int tw8846_afe_s_std(struct v4l2_subdev *sd, v4l2_std_id std)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);

	bk_pr_err("BK %s std:%x %s\n", __func__,(unsigned int)std, std & V4L2_STD_525_60 ? "60Hz":"50Hz");

	mutex_lock(&state->mutex);
	afe->curr_norm = std;
	mutex_unlock(&state->mutex);

	return 0;
}

static int tw8846_afe_querystd(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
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

	/* Read detected standard */
	ret = tw8846_afe_status(afe, NULL, std);

unlock:
	mutex_unlock(&state->mutex);

	return ret;
}

static int tw8846_afe_g_tvnorms(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	*norm = V4L2_STD_ALL;

	return 0;
}

static int tw8846_afe_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
	int ret;

	if(state->is_dummy) {
		*status = 0;
		return 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8846_afe_status(afe, status, NULL);
	mutex_unlock(&state->mutex);
	return ret;
}

static void wait_field(struct tw8846_state *state, int f)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;

	WriteTW88(client, 0xFF, 1);
	if(f) {
		while(1) {
        	tmp = ReadTW88(client, TW8846_AFE_STATUS_REG);
			if(tmp & TW8846_AFE_STATUS_VDLOSS)
				return;
			if((tmp & TW8846_AFE_STATUS_FIELD) ==0)
				break;			
		}
		while(1) {
        	tmp = ReadTW88(client, TW8846_AFE_STATUS_REG);
			if(tmp & TW8846_AFE_STATUS_VDLOSS)
				return;
			if(tmp & TW8846_AFE_STATUS_FIELD)
				break;			
		}
	}
	else {
		while(1) {
        	tmp = ReadTW88(client, TW8846_AFE_STATUS_REG);
			if(tmp & TW8846_AFE_STATUS_VDLOSS)
				return;
			if(tmp & TW8846_AFE_STATUS_FIELD)
				break;			
		}
		while(1) {
        	tmp = ReadTW88(client, TW8846_AFE_STATUS_REG);
			if(tmp & TW8846_AFE_STATUS_VDLOSS)
				return;
			if((tmp & TW8846_AFE_STATUS_FIELD) ==0)
				break;			
		}
	}
}
static int tw8846_afe_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
	int ret=0;
#ifdef BK_PR_ERR_MESSAGE
	struct i2c_client *client = state->client;
	u8 tmp;
#endif
    
	bk_pr_err("%s enable:%d\n",__func__, enable);

	mutex_lock(&state->mutex);

	afe->streaming = enable;
	//BK180529. Co-work with a patch on rcar_csi2_s_stream()
	if(enable)
		wait_field(state, 1);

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
#ifdef BK_PR_ERR_MESSAGE
		//read Field!!!
		if(state->is_dummy ==0) {
			WriteTW88(client, 0xFF, 1);
		    tmp = ReadTW88(client, 0x01);
			pr_err("Field:%d\n",tmp & 0x10 ? 1:0);
		}
#endif
	}

	mutex_unlock(&state->mutex);

	return ret;
}

static const struct v4l2_subdev_video_ops tw8846_afe_video_ops = {
	.s_routing = tw8846_afe_s_routing,
	.g_routing = tw8846_afe_g_routing,
//	int (*s_crystal_freq)(struct v4l2_subdev *sd, u32 freq, u32 flags);
	.g_std = tw8846_afe_g_std,
	.s_std = tw8846_afe_s_std,
//	int (*s_std_output)(struct v4l2_subdev *sd, v4l2_std_id std);
//	int (*g_std_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
	.querystd = tw8846_afe_querystd,
	.g_tvnorms = tw8846_afe_g_tvnorms,
//	int (*g_tvnorms_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
	.g_input_status = tw8846_afe_g_input_status,
	.s_stream = tw8846_afe_s_stream,
	.g_pixelaspect = tw8846_afe_g_pixelaspect,
//	int (*g_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//	int (*s_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//	int (*g_frame_interval)(struct v4l2_subdev *sd,
//				struct v4l2_subdev_frame_interval *interval);
//	int (*s_frame_interval)(struct v4l2_subdev *sd,
//				struct v4l2_subdev_frame_interval *interval);
//	int (*s_dv_timings)(struct v4l2_subdev *sd,
//			struct v4l2_dv_timings *timings);
//	int (*g_dv_timings)(struct v4l2_subdev *sd,
//			struct v4l2_dv_timings *timings);
//	int (*query_dv_timings)(struct v4l2_subdev *sd,
//			struct v4l2_dv_timings *timings);
//	int (*g_mbus_config)(struct v4l2_subdev *sd,
//			     struct v4l2_mbus_config *cfg);
//	int (*s_mbus_config)(struct v4l2_subdev *sd,
//			     const struct v4l2_mbus_config *cfg);
//	int (*s_rx_buffer)(struct v4l2_subdev *sd, void *buf,
//			   unsigned int *size);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 */
#if 0
static int tw8846_afe_propagate_pixelrate(struct tw8846_afe *afe)
{
	struct v4l2_subdev *sd;
	struct tw8846_csi2 *tx;
	unsigned int width, height, fps;

	sd = tw8846_get_remote_sd(&afe->pads[TW8846_AFE_CSI2_SOURCE]);
	if (!sd)
		return -ENOLINK;

	tx = tw8846_sd_to_csi2(sd);

	if(tx->input == TW8846_CSI2_AFE_SINK) {
		width = 720;
		height = afe->curr_norm & V4L2_STD_525_60 ? 480 : 576;
		fps = afe->curr_norm & V4L2_STD_525_60 ? 30 : 25;

		return tw8846_csi2_set_pixelrate(sd, width * height * fps);
	}
	return 0;
}
#endif

static int tw8846_afe_enum_mbus_code(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index != 0)
		return -EINVAL;

	code->code = MEDIA_BUS_FMT_UYVY8_2X8;

	return 0;
}

static int tw8846_afe_get_format(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_format *sdformat)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
	struct v4l2_mbus_framefmt *mbusformat;
	v4l2_std_id std = 0;
	u32 status;
	struct v4l2_mbus_framefmt *fmt;
    int ret;

	bk_pr_err("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);

    if (sdformat->pad != TW8846_AFE_CSI2_SOURCE)
		return -EINVAL;

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 

	fmt = &sdformat->format;
	memset(fmt, 0, sizeof(*fmt));

	fmt->code = MEDIA_BUS_FMT_UYVY8_2X8;
	fmt->colorspace = V4L2_COLORSPACE_SMPTE170M;
	fmt->field = V4L2_FIELD_INTERLACED; /* 4 */
	fmt->width = 720;

	if(state->is_dummy) {
		fmt->height = afe->curr_norm & V4L2_STD_525_60 ? 480 : 576;
		return 0;
	}

	ret = tw8846_afe_status(afe, &status, &std);
	if(status) {
		msleep(370);
		ret = tw8846_afe_status(afe, &status, &std);
	}
	if(status) {
		fmt->width = 720;	
		fmt->height = 480;	
	}
	else {
		fmt->width = 720;
		fmt->height = std & V4L2_STD_525_60 ? 480 : 576;

		/* update std */		
		afe->curr_norm = std;		
	}

	return 0;
}

static int tw8846_afe_set_format(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_format *sdformat)
{
	struct tw8846_afe *afe = tw8846_sd_to_afe(sd);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_mbus_framefmt *fmt;

	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_err("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		bk_pr_err("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code,
			sdformat->format.field);

	/* It makes no sense to get the format of the analog sink pads */
	if (sdformat->pad != TW8846_AFE_CSI2_SOURCE)
		return -EINVAL;

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		*mbusformat = sdformat->format;
		return 0;
	}

	fmt = &sdformat->format;

    if(state->is_dummy) {
		if(fmt->width==720 && fmt->height==576)
			afe->curr_norm = V4L2_STD_PAL;	
		else
			afe->curr_norm = V4L2_STD_NTSC;
        return 0;
	}

	/* nothing to do */
	return 0;
}



static const struct v4l2_subdev_pad_ops tw8846_afe_pad_ops = {
//	int (*init_cfg)(struct v4l2_subdev *sd,
//			struct v4l2_subdev_pad_config *cfg);
	.enum_mbus_code = tw8846_afe_enum_mbus_code,
//	int (*enum_frame_size)(struct v4l2_subdev *sd,
//			       struct v4l2_subdev_pad_config *cfg,
//			       struct v4l2_subdev_frame_size_enum *fse);
//	int (*enum_frame_interval)(struct v4l2_subdev *sd,
//				   struct v4l2_subdev_pad_config *cfg,
//				   struct v4l2_subdev_frame_interval_enum *fie);
	.get_fmt = tw8846_afe_get_format,
	.set_fmt = tw8846_afe_set_format,
//	int (*get_selection)(struct v4l2_subdev *sd,
//			     struct v4l2_subdev_pad_config *cfg,
//			     struct v4l2_subdev_selection *sel);
//	int (*set_selection)(struct v4l2_subdev *sd,
//			     struct v4l2_subdev_pad_config *cfg,
//			     struct v4l2_subdev_selection *sel);
//	int (*get_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//	int (*set_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//	int (*dv_timings_cap)(struct v4l2_subdev *sd,
//			      struct v4l2_dv_timings_cap *cap);
//	int (*enum_dv_timings)(struct v4l2_subdev *sd,
//			       struct v4l2_enum_dv_timings *timings);
#ifdef CONFIG_MEDIA_CONTROLLER
//	int (*link_validate)(struct v4l2_subdev *sd, struct media_link *link,
//			     struct v4l2_subdev_format *source_fmt,
//			     struct v4l2_subdev_format *sink_fmt);
#endif /* CONFIG_MEDIA_CONTROLLER */
//	int (*get_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,
//			      struct v4l2_mbus_frame_desc *fd);
//	int (*set_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,
//			      struct v4l2_mbus_frame_desc *fd);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */

static const struct v4l2_subdev_ops tw8846_afe_ops = {
	.video = &tw8846_afe_video_ops,
	.pad = &tw8846_afe_pad_ops,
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
#define TW8846_IA_CONTRAST_Y    0x11    /* Contrast REG111 */
#define TW8846_IA_CON_MIN	    0       /* Minimum contrast */
#define TW8846_IA_CON_DEF	    128     /* Default */
#define TW8846_IA_CON_MAX	    255     /* Maximum contrast */

/* Saturation Control */
#define TW8846_IA_CONTRAST_CB   0x13    /* Saturation Cb REG113 */
#define TW8846_IA_CONTRAST_CR   0x14    /* Saturation Cr REG114 */
#define TW8846_IA_SAT_MIN       0       /* Minimum saturation */
#define TW8846_IA_SAT_DEF       128     /* Default */
#define TW8846_IA_SAT_MAX       255     /* Maximum saturation */

/* Brightness Control */
#define TW8846_IA_BRIGHTNESS_Y  0x10    /* Brightness REG110 */
#define TW8846_IA_BRI_MIN       -128    /* Luma is -512d */
#define TW8846_IA_BRI_DEF       0       /* Luma is 0 */
#define TW8846_IA_BRI_MAX       127     /* Luma is 508d */

/* Hue Control */
#define TW8846_IA_HUE           0x15    /* Hue REG115 */
#define TW8846_IA_HUE_MIN	    0       /* -90 degree */
#define TW8846_IA_HUE_DEF	    32      /*   0 degree */
#define TW8846_IA_HUE_MAX	    63      /* +90 degree */

/* Sharpness */
#define TW8846_IA_SHARPNESS     0x12  /* Sharpness REG112 */
#define TW8846_IA_SHARP_MIN     0
#define TW8846_IA_SHARP_DEF     1
#define TW8846_IA_SHARP_MAX     15

static int tw8846_afe_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tw8846_afe *afe = tw8846_ctrl_to_afe(ctrl);
	struct tw8846_state *state = tw8846_afe_to_state(afe);
    struct i2c_client *client = state->client;
    u8 tmp;

    if(state->is_dummy)
        return 0;
	
    switch (ctrl->id) {
    case V4L2_CID_BRIGHTNESS:
		WriteTW88(client, 0xFF, 1);
        WriteTW88(client, (u8)TW8846_IA_BRIGHTNESS_Y,ctrl->val);
        break;
    case V4L2_CID_CONTRAST:
		WriteTW88(client, 0xFF, 1);
        WriteTW88(client, (u8)TW8846_IA_CONTRAST_Y,ctrl->val);
        break;
    case V4L2_CID_SATURATION:
		WriteTW88(client, 0xFF, 1);
        WriteTW88(client, (u8)TW8846_IA_CONTRAST_CB,ctrl->val);
        WriteTW88(client, (u8)TW8846_IA_CONTRAST_CR,ctrl->val);
        break;
    case V4L2_CID_HUE:
        tmp = ctrl->val;
        							 //convert SW to HW.
        if(tmp==32)       tmp = 32;  //32    =>32
        else if(tmp < 32) tmp += 33; //0..31 =>33..63
        else              tmp -= 33; //33..63=>0..31 
		WriteTW88(client, 0xFF, 1);
        WriteTW88(client, (u8)TW8846_IA_HUE, tmp);
        break;
    case V4L2_CID_BLACK_LEVEL:
		WriteTW88(client, 0xFF, 1);
        tmp = ReadTW88(client, 0x0C);
        if(ctrl->val) tmp |= 0x10;
        else            tmp &= ~0x10;
        WriteTW88(client, 0x0C, tmp);
        break;
    case V4L2_CID_AUTO_WHITE_BALANCE:
		WriteTW88(client, 0xFF, 1);
        tmp = ReadTW88(client, 0x80);
        if(ctrl->val) tmp |= 0x81;
        else    tmp &= ~0x81;
        WriteTW88(client, 0x80, tmp);
        break;
    case V4L2_CID_SHARPNESS:
		WriteTW88(client, 0xFF, 1);
        tmp = ReadTW88(client, 0x12);
        tmp &= 0xF0;
        tmp |= ctrl->val;
        WriteTW88(client, 0x12,tmp);
        break;
    case V4L2_CID_TEST_PATTERN:
		WriteTW88(client, 0xFF, 1);
        tmp = ReadTW88(client, 0x2F) & ~0x0A;
        if(ctrl->val==1) tmp |= 0x0A;
        else if(ctrl->val==2) tmp |= 0x08;
        WriteTW88(client, 0x2F, tmp);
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

static const struct v4l2_ctrl_ops tw8846_afe_ctrl_ops = {
	.s_ctrl = tw8846_afe_s_ctrl,
};

static int tw8846_afe_init_controls(struct tw8846_afe *afe)
{
	struct tw8846_state *state = tw8846_afe_to_state(afe);
    int ret;

	v4l2_ctrl_handler_init(&afe->ctrl_hdl, 5);

	/* Use our mutex for the controls */
	afe->ctrl_hdl.lock = &state->mutex;

    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8846_afe_ctrl_ops,
	    V4L2_CID_BRIGHTNESS, 
        TW8846_IA_BRI_MIN, TW8846_IA_BRI_MAX, 
        1, TW8846_IA_BRI_DEF);
    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8846_afe_ctrl_ops,
        V4L2_CID_CONTRAST, 
        TW8846_IA_CON_MIN, TW8846_IA_CON_MAX, 
        1, TW8846_IA_CON_DEF);
    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8846_afe_ctrl_ops,
        V4L2_CID_SATURATION, 
        TW8846_IA_SAT_MIN, TW8846_IA_SAT_MAX, 
        1, TW8846_IA_SAT_DEF);
    v4l2_ctrl_new_std(&afe->ctrl_hdl, &tw8846_afe_ctrl_ops,
        V4L2_CID_HUE, 
        TW8846_IA_HUE_MIN, TW8846_IA_HUE_MAX, 
        1, TW8846_IA_HUE_DEF);

	v4l2_ctrl_new_std_menu_items(&afe->ctrl_hdl, &tw8846_afe_ctrl_ops,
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

int tw8846_afe_init(struct tw8846_afe *afe)
{
	struct tw8846_state *state = tw8846_afe_to_state(afe);
	int ret;
	unsigned int i;

	afe->csi2_input = TW8846_AFE_AIN0_SINK;
	afe->streaming = false;
	afe->curr_norm = V4L2_STD_NTSC;

	tw8846_subdev_init(&afe->sd, state, &tw8846_afe_ops,
			    MEDIA_ENT_F_ATV_DECODER, "afe");
	pr_err("%s %s\n",__func__, afe->sd.name); 


	/* Identify the first connector found as a default input if set */
	for (i = TW8846_AFE_AIN0_SINK; i <= TW8846_AFE_AIN1_SINK; i++) {
		/* Inputs and ports are 1-indexed to match the data sheet */
		if (state->endpoints[i]) {
			afe->csi2_input = i;
			break;
		}
	}

	tw8846_afe_s_input(afe, afe->csi2_input);
	tw_dbg(state, "AFE Default input set to %d\n", afe->csi2_input);

	/* Entity pads and sinks are 0-indexed to match the pads */
	for (i = TW8846_AFE_AIN0_SINK; i <= TW8846_AFE_AIN1_SINK; i++)
		afe->pads[i].flags = MEDIA_PAD_FL_SINK;
	afe->pads[TW8846_AFE_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
#ifdef TW8846_REDUCE_LINKS
#else
	afe->pads[TW8846_AFE_VP1_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
	afe->pads[TW8846_AFE_VP2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
#endif
	ret = media_entity_pads_init(&afe->sd.entity, TW8846_AFE_NR_PADS,
			afe->pads);
	if (ret) {
        pr_err("AFE media_entity_pads_init\n");
		return ret;
    }
	ret = tw8846_afe_init_controls(afe);
	if (ret) {
        pr_err("AFE tw8846_afe_init_controls\n");
		goto error;
    }

	pr_debug("In %s success!\n",__func__);

	return 0;

error:
	media_entity_cleanup(&afe->sd.entity);

	return ret;
}

void tw8846_afe_cleanup(struct tw8846_afe *afe)
{
	v4l2_device_unregister_subdev(&afe->sd);
	media_entity_cleanup(&afe->sd.entity);
	v4l2_ctrl_handler_free(&afe->ctrl_hdl);
}


