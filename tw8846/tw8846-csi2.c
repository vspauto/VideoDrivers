/*
 * Driver for Renesas TW8846 CSI2 Transmitter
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

#include <linux/module.h>
#include <linux/mutex.h>

#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-ioctl.h>

#include <linux/delay.h>

#include "tw8846.h"

#define DEBUG

#ifdef CONFIG_BK_PR_ERR_MESSAGE
	#define	bk_pr_err(fmt,args...) pr_err(fmt,##args)
#else
	#define	bk_pr_err(fmt,args...)
#endif


static int tw8846_mipi_check(struct tw8846_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;

    if(state->is_dummy)
        return 0;

	WriteTW88(client, 0xFF, 0);
	tmp = ReadTW88(client, 0xF3);
	if(tmp <= 7)
		pr_err("tw8846 PLLM, M is too small. R0F3=%d\n", tmp);

	WriteTW88(client, 0xFF, 6);
	/* wait---max 100ms */
	for(i=0; i < 1000; i++) {
		tmp = ReadTW88(client, 0x94) & 0x80;
		if(tmp)
			break;
		udelay(100);
	}
	if(i) 
		bk_pr_err("wait MIPI_ON %d\n",i);

	if(tmp == 0) {
		WriteTW88(client, 0xFF, 0);
		tmp = ReadTW88(client, 0xF0) & 0x40;
		if(tmp==0) pr_err("ERROR tw8846 mipi MIPI_ON Fail, PLL Lock Fail.\n");
		else	   pr_err("ERROR tw8846 mipi MIPI_ON Fail.\n");
		return -1;
	}

	return 0;	
}

static int tw8846_mipi_pll_reset(struct tw8846_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;

    if(state->is_dummy)
        return 0;

	WriteTW88(client, 0xFF, 0);

	tmp = ReadTW88(client, 0xF0) & 0x40;
	if(tmp==0) {
		pr_err("tw8846 reset pllm\n");

		tmp = ReadTW88(client, 0xDE);
		WriteTW88(client, 0xDE, tmp | 0x04);
		WriteTW88(client, 0xDE, tmp & 0x04);
		/* wait---max 100ms */
		for(i=0; i < 1000; i++) {
			tmp = ReadTW88(client, 0xF0) & 0x40;
			if(tmp)
				break;
			udelay(100);
		}
		if(i) 
			pr_err("wait PLLM %d\n",i);
		if(tmp == 0)
			pr_err("ERROR %s pllm_lock\n",__func__);
	}
	return 0;	
}


static int tw8846_csi2_set_virtual_channel(struct tw8846_csi2 *tx,
					    unsigned int vc)
{
    struct tw8846_state *state = tw8846_csi2_to_state(tx);
    struct i2c_client *client = state->client;
    u8 tmp;
    //u8 reg;

    if(state->is_dummy)
        return 0;

	WriteTW88(client, 0xFF, 6);
    //reg = ReadTW88(client, 0x70);
    //WriteTW88(client, 0x70, reg | 0x80); /* MIPI PDN */

    tmp = ReadTW88(client, 0x7F) & 0xFC;
    WriteTW88(client, 0x7F, tmp | vc);

    //WriteTW88(client, 0x70, reg & ~0x80); /* MIPI PUP */

    return 0;
}


/* -----------------------------------------------------------------------------
 * v4l2_subdev_internal_ops
 *
 * We use the internal registered operation to be able to ensure that our
 * incremental subdevices (not connected in the forward path) can be registered
 * against the resulting video path and media device.
 */
static int tw8846_csi2_registered(struct v4l2_subdev *sd)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tx->state;
	struct v4l2_device *v4l2_dev;
	struct v4l2_subdev *src;
	int ret;
	int enabled;

	tw_err(state, "Registered %s (%s)", "TX", sd->name);

	v4l2_dev = sd->v4l2_dev;

	src = &state->afe.sd;
	if(tx->input == 0)
		enabled = MEDIA_LNK_FL_ENABLED;
	else
		enabled = 0;
	enabled |= MEDIA_LNK_FL_NOT_RVIN;
	if (!src->v4l2_dev) {
		ret = v4l2_device_register_subdev(v4l2_dev, src);
		if (ret) {
			pr_err("%s err 1\n",__func__);
			return ret;
		}
	}
	ret= media_create_pad_link(
		&src->entity, TW8846_AFE_CSI2_SOURCE,
		&tx->sd.entity, TW8846_CSI2_AFE_SINK,
		enabled);
	if(ret) {
			pr_err("%s err 2\n",__func__);
			return ret;
	}

	src = &state->dtva.sd;
	if(tx->input == 1)
		enabled = MEDIA_LNK_FL_ENABLED;
	else
		enabled = 0;
	enabled |= MEDIA_LNK_FL_NOT_RVIN;

	if (!src->v4l2_dev) {
		ret = v4l2_device_register_subdev(v4l2_dev, src);
		if (ret) {
			pr_err("%s err 3\n",__func__);
			return ret;
		}
	}
	ret= media_create_pad_link(
		&src->entity, TW8846_DTVA_CSI2_SOURCE,
		&tx->sd.entity, TW8846_CSI2_DTVA1_SINK,
		enabled);
	if(ret) {
			pr_err("%s err 4\n",__func__);
			return ret;
	}
	
	return 0;
}

static int tw8846_csi2_change_sink_pad_link(struct v4l2_subdev *sd)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tx->state;
	struct media_pad *source_pad;
	struct media_link *link;
	int enabled;
	int ret;

	source_pad = &state->afe.pads[TW8846_AFE_CSI2_SOURCE];
	link = media_entity_find_link(
				source_pad,
				&tx->pads[TW8846_CSI2_AFE_SINK]);
	if (link == NULL)
		return -EINVAL;
	if(tx->input==0) enabled = MEDIA_LNK_FL_ENABLED;
	else			 enabled = 0;
	enabled |= MEDIA_LNK_FL_NOT_RVIN;

	ret = media_entity_setup_link(link, enabled);
	if(ret)
		return -EINVAL;

	source_pad = &state->dtva.pads[TW8846_DTVA_CSI2_SOURCE];
	link = media_entity_find_link(
				source_pad,
				&tx->pads[TW8846_CSI2_AFE_SINK]);
	if (link == NULL)
		return -EINVAL;
	if(tx->input==1) enabled = MEDIA_LNK_FL_ENABLED;
	else			 enabled = 0;
	enabled |= MEDIA_LNK_FL_NOT_RVIN;

	ret = media_entity_setup_link(link, enabled);
	if(ret)
		return -EINVAL;

	return 0;
}


static const struct v4l2_subdev_internal_ops tw8846_csi2_internal_ops = {
	.registered = tw8846_csi2_registered,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_core_ops
 */
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
static int tw8846_csi2_core_g_register(struct v4l2_subdev *sd, struct v4l2_dbg_register *reg)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tw8846_csi2_to_state(tx);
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
static int tw8846_csi2_core_s_register(struct v4l2_subdev *sd, const struct v4l2_dbg_register *reg)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tw8846_csi2_to_state(tx);
    struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

    if(reg->match.addr != TW8846_I2C_IO)
        return -EINVAL;

    WriteTW88(client, (u8)reg->reg, (u8)reg->val);
    return 0;
}
#endif

static const struct v4l2_subdev_core_ops tw8846_csi2_core_ops = {
//	int (*log_status)(struct v4l2_subdev *sd);
//	int (*s_io_pin_config)(struct v4l2_subdev *sd, size_t n,
//				      struct v4l2_subdev_io_pin_config *pincfg);
//	int (*init)(struct v4l2_subdev *sd, u32 val);
//	int (*load_fw)(struct v4l2_subdev *sd);
//	int (*reset)(struct v4l2_subdev *sd, u32 val);
//	int (*s_gpio)(struct v4l2_subdev *sd, u32 val);
//	long (*ioctl)(struct v4l2_subdev *sd, unsigned int cmd, void *arg);
#ifdef CONFIG_COMPAT
//	long (*compat_ioctl32)(struct v4l2_subdev *sd, unsigned int cmd,
//			       unsigned long arg);
#endif
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
	.g_register = tw8846_csi2_core_g_register,
	.s_register = tw8846_csi2_core_s_register,
#endif
//	int (*s_power)(struct v4l2_subdev *sd, int on);
//	int (*interrupt_service_routine)(struct v4l2_subdev *sd,
//						u32 status, bool *handled);
//	int (*subscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//			       struct v4l2_event_subscription *sub);
//	int (*unsubscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//				 struct v4l2_event_subscription *sub);
};



/* -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 */


static int tw8846_csi2_s_routing(struct v4l2_subdev *sd, u32 input, u32 output, u32 config)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tw8846_csi2_to_state(tx);
    struct i2c_client *client = state->client;
	u8 tmp;
	int ret = 0;

	mutex_lock(&state->mutex);
	if(input >= TW8846_CSI2_SOURCE) {
        pr_err("%s input %d too big\n",__func__,input);
        input = TW8846_CSI2_DTVA1_SINK;
    }	

	if(tx->input != input) {
		if(state->is_dummy ==0) { 			
			WriteTW88(client, 0xFF,0x06); 
			tmp = ReadTW88(client, 0x60) & 0xF0;
			if(tx->input)
				tmp += tx->input;	
			WriteTW88(client, 0x60, tmp);
		}
		
		tx->input = input;		
		ret = tw8846_csi2_change_sink_pad_link(sd); 
	}
	mutex_unlock(&state->mutex);
	return ret;
}
static int tw8846_csi2_g_routing(struct v4l2_subdev *sd, u32 *input, u32 *output, u32 *config)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);

	if(input==0
    || output==0
    || config==0) {
		pr_err("%s: FAIL\n", __func__);
		return -EINVAL;
	}

	*input = tx->input;
	*output = TW8846_CSI2_SOURCE;
	*config = 1;

	return 0;	
}


static int tw8846_csi2_g_std(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct v4l2_subdev *src;
	struct tw8846_state *state = tx->state;

	if(tx->input == TW8846_CSI2_DTVA1_SINK)
		src = &state->dtva.sd; 
		/*src=tw8846_get_remote_sd(&tx->pads[TW8846_CSI2_DTVA1_SINK]);*/
	else
		src = &state->afe.sd; 
		/*src=tw8846_get_remote_sd(&tx->pads[TW8846_CSI2_AFE_SINK]);*/
	if (!src)
		return -EPIPE;

	return v4l2_subdev_call(src, video, g_std, std);
}

static int tw8846_csi2_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct v4l2_subdev *src;
	struct tw8846_state *state = tx->state;

	bk_pr_err("%s enable:%d\n", __func__, enable);

	if(tx->input == TW8846_CSI2_DTVA1_SINK)
		src = &state->dtva.sd; 
		/*src=tw8846_get_remote_sd(&tx->pads[TW8846_CSI2_DTVA1_SINK]);*/
	else
		src = &state->afe.sd; 
		/*src=tw8846_get_remote_sd(&tx->pads[TW8846_CSI2_AFE_SINK]);*/

	if (!src)
		return -EPIPE;

	return v4l2_subdev_call(src, video, s_stream, enable);
}

/* @g_mbus_config: get supported mediabus configurations */
static int tw8846_csi2_g_mbus_config(struct v4l2_subdev *sd,
					struct v4l2_mbus_config *cfg)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);

	memset(cfg, sizeof(cfg), 0);

    cfg->type = V4L2_MBUS_CSI2_DPHY;
    cfg->flags = V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;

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

    return 0;
}
/* @s_mbus_config: set a certain mediabus configuration. */
static int tw8846_csi2_s_mbus_config(struct v4l2_subdev *sd,const struct v4l2_mbus_config *cfg)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);

    if(cfg->type != V4L2_MBUS_CSI2_DPHY)
        return 0;
	
	tx->lane = 0;
	if(cfg->flags & V4L2_MBUS_CSI2_1_LANE)  tx->lane++;
	if(cfg->flags & V4L2_MBUS_CSI2_2_LANE)  tx->lane++;
	if(cfg->flags & V4L2_MBUS_CSI2_3_LANE)  tx->lane++;
	if(cfg->flags & V4L2_MBUS_CSI2_4_LANE)  tx->lane++;

    /* On which channels it can send video data */
    if     (cfg->flags & V4L2_MBUS_CSI2_CHANNEL_0)  tx->vc_ch = 0;
    else if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_1)  tx->vc_ch = 1;
    else if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_2)  tx->vc_ch = 2;
    else                                            tx->vc_ch = 3;

	
	return 0;
}

static const struct v4l2_subdev_video_ops tw8846_csi2_video_ops = {
	.s_routing = tw8846_csi2_s_routing,
	.g_routing = tw8846_csi2_g_routing,
//	int (*s_crystal_freq)(struct v4l2_subdev *sd, u32 freq, u32 flags);
	.g_std = tw8846_csi2_g_std,
//	int (*s_std)(struct v4l2_subdev *sd, v4l2_std_id norm);
//	int (*s_std_output)(struct v4l2_subdev *sd, v4l2_std_id std);
//	int (*g_std_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
//	int (*querystd)(struct v4l2_subdev *sd, v4l2_std_id *std);
//	int (*g_tvnorms)(struct v4l2_subdev *sd, v4l2_std_id *std);
//	int (*g_tvnorms_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
//	int (*g_input_status)(struct v4l2_subdev *sd, u32 *status);
	.s_stream = tw8846_csi2_s_stream,
//	int (*g_pixelaspect)(struct v4l2_subdev *sd, struct v4l2_fract *aspect);
//	int (*g_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//	int (*s_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//	int (*g_frame_interval)(struct v4l2_subdev *sd,	struct v4l2_subdev_frame_interval *interval);
//	int (*s_frame_interval)(struct v4l2_subdev *sd,	struct v4l2_subdev_frame_interval *interval);
//	int (*s_dv_timings)(struct v4l2_subdev *sd,	struct v4l2_dv_timings *timings);
//	int (*g_dv_timings)(struct v4l2_subdev *sd,	struct v4l2_dv_timings *timings);
//	int (*query_dv_timings)(struct v4l2_subdev *sd,	struct v4l2_dv_timings *timings);
	.g_mbus_config = tw8846_csi2_g_mbus_config,
	.s_mbus_config = tw8846_csi2_s_mbus_config,
//	int (*s_rx_buffer)(struct v4l2_subdev *sd, void *buf,  unsigned int *size);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 *
 * The CSI2 bus pads are ignorant to the data sizes or formats.
 * But we must support setting the pad formats for format propagation.
 */
static int tw8846_csi2_enum_mbus_code(struct v4l2_subdev *sd,
			struct v4l2_subdev_pad_config *cfg,
			struct v4l2_subdev_mbus_code_enum *code)
{
	pr_err("%s pad:%d index:%d code:0x%x which:0x%x\n",
		__func__, code->pad, code->index, code->code, code->which);

	if(code->index == 0)
		code->code = MEDIA_BUS_FMT_RGB888_1X24; /* It means BGRA */
	else if(code->index == 1)
		code->code = MEDIA_BUS_FMT_UYVY8_1X16;
	else if(code->index == 2)
		code->code = MEDIA_BUS_FMT_UYVY8_2X8;
	else
		return -EINVAL;

	return 0;
}

static struct v4l2_mbus_framefmt *tw8846_csi2_get_pad_format(
			struct v4l2_subdev *sd,
			struct v4l2_subdev_pad_config *cfg,
		unsigned int pad, u32 which)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);

	if (which == V4L2_SUBDEV_FORMAT_TRY)
		return v4l2_subdev_get_try_format(sd, cfg, pad);

	return &tx->format;
}

static int tw8846_csi2_get_format(struct v4l2_subdev *sd,
			struct v4l2_subdev_pad_config *cfg,
			struct v4l2_subdev_format *sdformat)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tx->state;
	struct v4l2_mbus_framefmt *mbusformat;

	pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);


	mbusformat = tw8846_csi2_get_pad_format(sd, cfg, sdformat->pad,
						 sdformat->which);
	if (!mbusformat)
		return -EINVAL;

	mutex_lock(&state->mutex);
	sdformat->format = *mbusformat;
	mutex_unlock(&state->mutex);

	bk_pr_err("%s %dx%d code:0x%x field:0x%x\n",
		__func__,
		mbusformat->width, mbusformat->height, mbusformat->code, mbusformat->field);

	return 0;
}

static int tw8846_csi2_set_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);
	struct tw8846_state *state = tx->state;
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_mbus_framefmt *sink_fmt;
	int ret = 0;
	struct v4l2_bt_timings *bt;
	unsigned int fps;

	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_err("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		bk_pr_err("%s %s pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code, sdformat->format.field);


	mbusformat = tw8846_csi2_get_pad_format(sd, cfg, sdformat->pad,
						 sdformat->which);
	if (!mbusformat)
		return -EINVAL;

	mutex_lock(&state->mutex);

	if (sdformat->pad == TW8846_CSI2_SOURCE) {
		sink_fmt = tw8846_csi2_get_pad_format(sd, cfg,
					       tx->input,
					       sdformat->which);
		bk_pr_err("tx->input:%s sink_fmt %dx%d code:%x field:%x\n",
			tx->input==TW8846_CSI2_AFE_SINK ? "AFE_SINK" : "DTVA1_SINK",
			sink_fmt->width,sink_fmt->height,
			sink_fmt->code,sink_fmt->field);

		if (!sink_fmt) {
			ret = -EINVAL;
			goto unlock;
		}

		if(tx->input == TW8846_CSI2_DTVA1_SINK) {
			/*BKFYI. tw8846_dtv_propagate_to_csi2() updates timings.bt */
			bt = &tx->timings.bt;         
			fps = DIV_ROUND_CLOSEST_ULL(bt->pixelclock,
							V4L2_DV_BT_FRAME_WIDTH(bt) *
							V4L2_DV_BT_FRAME_HEIGHT(bt));
			bk_pr_err("%s %dx%d pclock:%lld fps:%d rate:%lld\n",__func__,bt->width,bt->height,
				bt->pixelclock,
				fps,
				(s64)bt->width * bt->height * fps);
			ret= tw8846_csi2_set_pixelrate(sd, bt->width * bt->height * fps);

			ret = tw8846_mipi_update_dtv(state, &sdformat->format, fps);
			ret = tw8846_mipi_pll_reset(state);
			ret = tw8846_mipi_check(state);
		}
		else if(tx->input == TW8846_CSI2_AFE_SINK) {
			fps = sink_fmt->height == 576 ? 25:30;
			ret = tw8846_csi2_set_pixelrate(sd, sink_fmt->width * sink_fmt->height * fps);
			
			ret = tw8846_mipi_update_afe(state);
			ret = tw8846_mipi_pll_reset(state);
			ret = tw8846_mipi_check(state);
		}

		if(sink_fmt->code != sdformat->format.code) {
			pr_err("%s CSC %x->%x\n", __func__,
				sink_fmt->code, sdformat->format.code);
		}
	}

	*mbusformat = sdformat->format; /* save */

unlock:
	mutex_unlock(&state->mutex);

	return ret;
}

/* for rcsi2_get_active_lanes() */
static int tw8846_csi2_get_mbus_config(struct v4l2_subdev *sd,
    unsigned int pad, struct v4l2_mbus_config *cfg)
{
    struct tw8846_csi2 *tx = tw8846_sd_to_csi2(sd);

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
    //if(tx->continous_clock)
    //    cfg->flags |= V4L2_MBUS_CSI2_CONTINUOUS_CLOCK;     
    //else
        cfg->flags |= V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;

    return 0;
}


static const struct v4l2_subdev_pad_ops tw8846_csi2_pad_ops = {
//	int (*init_cfg)(struct v4l2_subdev *sd,
//			struct v4l2_subdev_pad_config *cfg);
//	int (*enum_mbus_code)(struct v4l2_subdev *sd,
//			      struct v4l2_subdev_pad_config *cfg,
//			      struct v4l2_subdev_mbus_code_enum *code);
	.enum_mbus_code = tw8846_csi2_enum_mbus_code,
//	int (*enum_frame_size)(struct v4l2_subdev *sd,
//			       struct v4l2_subdev_pad_config *cfg,
//			       struct v4l2_subdev_frame_size_enum *fse);
//	int (*enum_frame_interval)(struct v4l2_subdev *sd,
//				   struct v4l2_subdev_pad_config *cfg,
//				   struct v4l2_subdev_frame_interval_enum *fie);
	.get_fmt = tw8846_csi2_get_format,
	.set_fmt = tw8846_csi2_set_format,
    .get_mbus_config = tw8846_csi2_get_mbus_config,	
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
//	int (*link_validate)(struct v4l2_subdev *sd, 
//				struct media_link *link,struct v4l2_subdev_format *source_fmt,
//			     struct v4l2_subdev_format *sink_fmt);
#endif /* CONFIG_MEDIA_CONTROLLER */
//	int (*get_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,struct v4l2_mbus_frame_desc *fd);
//	int (*set_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,struct v4l2_mbus_frame_desc *fd);
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */

static const struct v4l2_subdev_ops tw8846_csi2_ops = {
	.core = &tw8846_csi2_core_ops,
	.video = &tw8846_csi2_video_ops,
	.pad = &tw8846_csi2_pad_ops,
};

/* -----------------------------------------------------------------------------
 * Subdev module and controls
 */

int tw8846_csi2_set_pixelrate(struct v4l2_subdev *sd, s64 rate)
{
	struct v4l2_ctrl *ctrl;

	pr_debug("%s rate:%lld\n", __func__,rate);

	ctrl = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_PIXEL_RATE);
	if (!ctrl)
		return -EINVAL;

	return v4l2_ctrl_s_ctrl_int64(ctrl, rate);
}

static int tw8846_csi2_s_ctrl(struct v4l2_ctrl *ctrl)
{
	switch (ctrl->id) {
	case V4L2_CID_PIXEL_RATE:
		return 0;
	default:
		return -EINVAL;
	}
}

static const struct v4l2_ctrl_ops tw8846_csi2_ctrl_ops = {
	.s_ctrl = tw8846_csi2_s_ctrl,
};

static int tw8846_csi2_init_controls(struct tw8846_csi2 *tx)
{
	v4l2_ctrl_handler_init(&tx->ctrl_hdl, 1);

	v4l2_ctrl_new_std(&tx->ctrl_hdl, &tw8846_csi2_ctrl_ops,
			  V4L2_CID_PIXEL_RATE, 1, INT_MAX, 1, 1);

	tx->sd.ctrl_handler = &tx->ctrl_hdl;
	if (tx->ctrl_hdl.error) {
		v4l2_ctrl_handler_free(&tx->ctrl_hdl);
		return tx->ctrl_hdl.error;
	}
	return v4l2_ctrl_handler_setup(&tx->ctrl_hdl);
}

int tw8846_csi2_init(struct tw8846_state *state, struct tw8846_csi2 *tx)
{
	struct device_node *ep;
	int ret;
	unsigned int ch;

    pr_debug("In tw8846_csi2_init\n");

	/* We can use container_of to get back to the state. Because 1 TX */
	tx->state = state;
	tx->input = TW8846_CSI2_DTVA1_SINK;

	ep = state->endpoints[TW8846_PORT_CSI2];
	if (!ep) {
		tw_err(state, "No endpoint found for %s\n", "tx");
		return -ENODEV;
	}

	ch = 0;
	//------------------------------------
	//BKTODO read virtual-channel from Device Tree, for example:
	//if (of_property_read_u32(ep, "virtual-channel", &ch))
	//	ch = 0;
	//
	//if (ch > 3) {
    //    pr_err("CSI2_TX ch > 3\n");
	//	return -EINVAL;
    //}
	//------------------------------------
    tx->vc_ch = ch;
    pr_debug("CSI2_TX ch:%d\n", ch);


	/* Initialise the virtual channel */
	tw8846_csi2_set_virtual_channel(tx, ch);

	tw8846_subdev_init(&tx->sd, state, &tw8846_csi2_ops,
			    MEDIA_ENT_F_UNKNOWN, "tx");
	pr_err("%s %s\n",__func__, tx->sd.name); 

	/* Ensure that matching is based upon the endpoint fwnodes */
	tx->sd.fwnode = of_fwnode_handle(ep);

	/* Register internal ops for incremental subdev registration */
	tx->sd.internal_ops = &tw8846_csi2_internal_ops;
#ifdef TW8846_REDUCE_LINKS
	tx->pads[TW8846_CSI2_AFE_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_DTVA1_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
#else
	tx->pads[TW8846_CSI2_AFE_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_DTVA1_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_DTVA2_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_DTVB1_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_DTVB2_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_LVDSRX1_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_LVDSRX2_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_VP2_SINK].flags = MEDIA_PAD_FL_SINK;
	tx->pads[TW8846_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
#endif

	ret = media_entity_pads_init(&tx->sd.entity, 
			TW8846_CSI2_NR_PADS, tx->pads);
	if (ret) {
        pr_err("TX media_entity_pads_init\n");
		return ret;
    }
	ret = tw8846_csi2_init_controls(tx);
	if (ret) {
        pr_err("TX tw8846_csi2_init_controls\n");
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

void tw8846_csi2_cleanup(struct tw8846_csi2 *tx)
{
	v4l2_async_unregister_subdev(&tx->sd);
	media_entity_cleanup(&tx->sd.entity);
	v4l2_ctrl_handler_free(&tx->ctrl_hdl);
}

