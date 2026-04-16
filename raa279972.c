/*
 * Driver for Renesas RAA279972 Analog High-definition Link (AHL) receiver
 *
 * Copyright (C) 2020-2024 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 */

/**
Topology
========
                         +----+           +----+           +----+
       +-----+    AHL    |    | MIPITX    |    |(1) ==> (0)|VIN0|
 ~~~(0)|9971 |(1) ==> (0)|    |(2) ==> (0)|mipi|           +----+
       +-----+           |9972| 2Lane     |csi |(2)  ~~~    VIN1
                 CVBS (1)|    |           |    |(3)  ~~~    VIN2
                         |    |           |    |(4)  ~~~    VIN3
                         +----+           +----+
*/
/*
Change History
TODO R2C9[1:0]=00b,R2C7[7]=0.
		colorspace = V4L2_COLORSPACE_SMPTE170M;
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
#include <uapi/linux/v4l2-dv-timings.h>
#include "raa279972-reg.h"

/**
 * Support TW8842 Panel
 */
#define SUPPORT_8842

/**
 * Enable TestPattern if no 9971, or VDLOSS.
 */
#define USE_TESTPATTERN_IF_FAILED

/**
 * I2C routines can be retried if it has an error.
 * If you want this retry routine, use DO_I2C_RETRY_ROUTINE.
 */
//#define DO_I2C_RETRY_ROUTINE


/**
 * print message
 * use dmesg
 */
#define bk_pr_err(fmt,args...)		pr_err(fmt,##args)
#define bk_pr_debug(fmt,args...)	pr_debug(fmt,##args)
#define bk_pr_debugxx(fmt,args...)	pr_debug(fmt,##args)
#define bk_pr_info(fmt,args...)		pr_err(fmt,##args)
#define bk_pr_warning(fmt,args...)	pr_debug(fmt,##args)

/**
 * I2C slave addresses on AHL2 comparison board 
 */
#define RAA279972_I2C_IO		0x3D	/**< 0x7A on 8bit */
#define RAA279971_I2C_IO		0x16	/**< 0x28 on 8Bit */
#define SIL9135_I2C_IO			0x30	/**< 0x60 on 8bit */

#define RAA279972_CHIP_ID		0x72	/* reg000 value */
#define RAA279971_CHIP_ID		0x71
#define RAA278842_CHIP_ID		0x42
#define SIL9135_CHIP_ID0		0x91
#define SIL9135_CHIP_ID1		0x35

/**
 * raa279972 ports
 */
enum raa279972_ports {
	RAA279972_PORT_AHD  = 0,	/* default. AHL input */
	RAA279972_PORT_AFE  = 1,	/* CVBS1 on D0(or S0). R102[2:0] */
	RAA279972_PORT_CSI2 = 2,	/* output: MIPI_TX */
	RAA279972_PORT_MAX  = 3,
};
#define RAA279972_CSI2_SOURCE RAA279972_PORT_CSI2
#define RAA279972_CSI2_NR_PADS RAA279972_PORT_MAX

/**
 * raa279972_state
 */
struct raa279972_state {
	struct device *dev;
	struct i2c_client *client;
	struct mutex mutex;

	int is_dummy;
	atomic_t use_count;
	int debug;

	struct v4l2_subdev sd;				/* for root */
	struct fwnode_handle *sd_fwnode;	/* for root */
	struct media_pad	pad;			/* for root */
	struct v4l2_ctrl_handler ctrl_hdl;

	struct device_node *endpoints[RAA279972_PORT_MAX];
	struct media_pad pads[RAA279972_CSI2_NR_PADS];

	int dt;			/* input data type. 0:UYVY 1:BGR */
	int pclk;		/* input pixel clock */
	int csi_rate;	/* output MIPI-CSI2 rate */
	int clock;		/* 0:default(non-continuous) 1:continuous 2:non-continuous */
	int lanes;		/* output MIPI-CSI2 lanes */
	int vc;			/* output MIPI-CSI2 VirtualChannel */

	int vid_source;	/* 0:ISP 1:HDMI 2:AHD (wo CCH) */
	int vid_media;	/* 0:DVP 1:BT656 2:MIPIRX */
	int vid_format;	/* 0:720P30 1:720P60 2:1080P30 3:720P59 */
	int cch;		/* 1:enable */
	int panel;		/* 0:disable, 720 or 1080 */

	struct v4l2_mbus_framefmt format;

	v4l2_std_id curr_norm;			/**< for AFE */
	int afe_field;					
	struct v4l2_dv_timings timings;	/**< for AHD */
	struct v4l2_fract aspect_ratio;
	struct v4l2_subdev_frame_interval fi;

	int input;  /**< AHD or AFE */
	bool streaming;
};
#define raa279972_sd_to_state(a) container_of(a, struct raa279972_state, sd)
#define raa279972_clinet_to_state(a) container_of(a, struct raa279972_state, client)
#define raa279972_ctrl_to_state(ctrl) container_of(ctrl->handler, struct raa279972_state, ctrl_hdl)
#define sd_to_state(a) container_of(a, struct raa279972_state, sd)
#define clinet_to_state(a) container_of(a, struct raa279972_state, client)

/**
 * (state->vid_media == 2) uses 16bit bus.
 * others are using 8bit bus and need a double clock.
 */
static int is_double_clk(struct raa279972_state *state)
{
	if(state->vid_source == 1 && state->vid_media == 2)
		/* UYVY(16bpp) on 16bit bus */
		return 0; /* UYVY(16bpp) on 16bit bus */
	/* UYVY(16bpp) on 8bit bus */
	/* Yes, it is a double clock */
	return 1; 
}

//-------------------------------------------------------------------
//-------------------------------------------------------------------
#define RAA279972_AHD_MIN_WIDTH			720
#define RAA279972_AHD_MIN_HEIGHT		480
#define RAA279972_AHD_MAX_WIDTH			1920
#define RAA279972_AHD_MAX_HEIGHT		1080
#define RAA279972_AHD_MIN_PIXELCLOCK	13500000
#define RAA279972_AHD_MAX_PIXELCLOCK	74250000

static const struct v4l2_dv_timings_cap raa279972_ahd_timings_cap = {
	.type = V4L2_DV_BT_656_1120,
	/* keep this initialization for compatibility with GCC < 4.4.6 */
	.reserved = { 0 },

	V4L2_INIT_BT_TIMINGS(RAA279972_AHD_MIN_WIDTH, RAA279972_AHD_MAX_WIDTH,
		RAA279972_AHD_MIN_HEIGHT, RAA279972_AHD_MAX_HEIGHT,
		RAA279972_AHD_MIN_PIXELCLOCK,
		RAA279972_AHD_MAX_PIXELCLOCK,
		V4L2_DV_BT_STD_CEA861 | V4L2_DV_BT_STD_DMT,
		V4L2_DV_BT_CAP_PROGRESSIVE)
};

#define AHD_VIDEO_ID_1280X720P30_37M	0
#define AHD_VIDEO_ID_1280X720P60		1
#define AHD_VIDEO_ID_1920X1080P30		2
#define AHD_VIDEO_ID_1280X720P59_94		3
#define AHD_VIDEO_ID_1280X720P30_74M	4	/* TBD */
#define AHD_VIDEO_ID_720X480I60			5	/* for NTSC */
#define AHD_VIDEO_ID_720X576I50			6	/* for PAL */
#define AHD_VIDEO_ID_720X480P60			7	/* TBD */
#define AHD_VIDEO_ID_720X576P50			8	/* TBD */
#define AHD_VIDEO_ID_640X480P60			9	/* TBD */
#define AHD_VIDEO_ID_MAX				10

struct raa279972_ahd_video_standards {
	struct v4l2_dv_timings timings;
	u8 vid_std;
	u32 numerator;
	u32 denominator;
};

static const struct raa279972_ahd_video_standards raa279972_ahd_video_standards[] = {
	{ V4L2_DV_BT_CEA_1280X720P30_37M,   63, 1,30 },		//0:720P30_37M
	{ V4L2_DV_BT_CEA_1280X720P60,        4, 1,60 },		//1:1280x720
	{ V4L2_DV_BT_CEA_1920X1080P30,      34, 1,30 },		//2:1080P30
	{ V4L2_DV_BT_CEA_1280X720P59_94,     4, 100,5994 },	//3:1280x720 59.94Hz
	{ V4L2_DV_BT_CEA_1280X720P30,       62, 1,30 },		//4:720P30_74M
	{ V4L2_DV_BT_CEA_720X480I59_94,      6, 1,60 },		//5:480I for NTSC
	{ V4L2_DV_BT_CEA_720X576I50,        21, 1,50 },		//6:576I for PAL
	{ V4L2_DV_BT_CEA_720X480P59_94,      6, 1,60 },		//7:480P
	{ V4L2_DV_BT_CEA_720X576P50,        21, 1,50 },		//8:576P
	{ V4L2_DV_BT_CEA_640X480P59_94,      1, 1,60 },		//9:640x480 --Not Support
};

/* BKNote: we support only V4L2_PIX_FMT_UYVY. "u32 pixelformat" is removed */
struct raa279972_video_standards {
	char desc[32];
	u8 vid_std;
	u8 mipi_lane;
	struct v4l2_dv_timings timings;
	u32 numerator;
	u32 denominator; 
	int vid_format;
};

static const struct raa279972_video_standards raa279972_prim_mode_cea[] = {
	{ "720P30_37M 1",62,1, V4L2_DV_BT_CEA_1280X720P30_37M,	1,30,	  AHD_VIDEO_ID_1280X720P30_37M },
	{ "720P30_37M 2",62,2, V4L2_DV_BT_CEA_1280X720P30_37M,	1,30,	  AHD_VIDEO_ID_1280X720P30_37M },

	{ "720P60 1",	  4,1, V4L2_DV_BT_CEA_1280X720P60,		1,60,	  AHD_VIDEO_ID_1280X720P60},
	{ "720P60 2",	  4,2, V4L2_DV_BT_CEA_1280X720P60,		1,60,	  AHD_VIDEO_ID_1280X720P60},

	{ "1080P30 1",	 34,1, V4L2_DV_BT_CEA_1920X1080P30,		1,30,	  AHD_VIDEO_ID_1920X1080P30},
	{ "1080P30 2",	 34,2, V4L2_DV_BT_CEA_1920X1080P30,		1,30,	  AHD_VIDEO_ID_1920X1080P30},

	{ "720P59.94 1",  4,1, V4L2_DV_BT_CEA_1280X720P59_94,	100,5994, AHD_VIDEO_ID_1280X720P59_94},
	{ "720P59.94 2",  4,2, V4L2_DV_BT_CEA_1280X720P59_94,	100,5994, AHD_VIDEO_ID_1280X720P59_94},

	{ "720P30_74M 1",62,1, V4L2_DV_BT_CEA_1280X720P30,		1,30,	  AHD_VIDEO_ID_1280X720P30_74M},
	{ "720P30_74M 2",62,2, V4L2_DV_BT_CEA_1280X720P30,		1,30,	  AHD_VIDEO_ID_1280X720P30_74M},

	{ "480P 1",		  2,1, V4L2_DV_BT_CEA_720X480P59_94,	1,60,	  AHD_VIDEO_ID_720X480P60},
	{ "480P 2",		  2,2, V4L2_DV_BT_CEA_720X480P59_94,	1,60,	  AHD_VIDEO_ID_720X480P60},
	{ "576P 1",		 17,1, V4L2_DV_BT_CEA_720X576P50,		1,50,	  AHD_VIDEO_ID_720X576P50},
	{ "576P 2",		 17,2, V4L2_DV_BT_CEA_720X576P50,		1,50,	  AHD_VIDEO_ID_720X576P50},
	{ "480I 1",		  6,1, V4L2_DV_BT_CEA_720X480I59_94,	1,60,	  AHD_VIDEO_ID_720X480I60},
	{ "576I 1",		 21,1, V4L2_DV_BT_CEA_720X576I50,		1,50,	  AHD_VIDEO_ID_720X576I50},
	{ "auto",		  1,1, V4L2_DV_BT_CEA_640X480P59_94,	1,60,	  AHD_VIDEO_ID_640X480P60},
	{} /* last */
};

/**
 * return the expected pic_height 
 */
static int picture_height(struct raa279972_state *state)
{
	if(state->input == RAA279972_PORT_AFE) {
		if(state->curr_norm & V4L2_STD_525_60) /* or V4L2_STD_625_50 */
			return 480; /* NTSC */
		return 576; /* PAL */
	}

	switch(state->vid_format) {
	case AHD_VIDEO_ID_1280X720P30_37M:	return 720;
	case AHD_VIDEO_ID_1280X720P60:		return 720;
	case AHD_VIDEO_ID_1920X1080P30:		return 1080;
	case AHD_VIDEO_ID_1280X720P59_94:	return 720;
	case AHD_VIDEO_ID_1280X720P30_74M:	return 720;
	case AHD_VIDEO_ID_720X480I60:		return 480;
	case AHD_VIDEO_ID_720X576I50:		return 576;
	case AHD_VIDEO_ID_720X480P60:		return 480;
	case AHD_VIDEO_ID_720X576P50:		return 576;
	case AHD_VIDEO_ID_640X480P60:		return 480;
	default:							return 720;
	}
}

//-------------------------------------------------------------------
// print format
//-------------------------------------------------------------------

#define __v4l2_fmt(f) \
	((f) >>  0) & 0xFF, \
	((f) >>  8) & 0xFF, \
	((f) >> 16) & 0xFF, \
	((f) >> 24) & 0xFF

/**
 * print Try or Avtive 
 */
#if 0 
static char *which_to_str(int which)
{
	if(which)   return "Active";
	else		return "Try";
}
#endif

/**
 * if it return NULL,
 * use below to print out code number 
 *  char buff[16];
 *  sprintf(buff, "Unknown:0x%04x", code);
 */
static char *code_to_str(u32 code)
{
	if(code==MEDIA_BUS_FMT_UYVY8_2X8)   return "UYVY_2X8";		//0x2006
	if(code==MEDIA_BUS_FMT_UYVY8_1X16)  return "UYVY_1X16";		//0x200f
	if(code==MEDIA_BUS_FMT_YUYV8_1X16)  return "YUYV8_1X16";	//0x2011
	if(code==MEDIA_BUS_FMT_BGR888_1X24) return "BGR888_1X24";	//0x1013
	if(code==MEDIA_BUS_FMT_RGB888_1X24) return "RGB888_1X24";	//0x100a
	if(code==MEDIA_BUS_FMT_YUYV8_2X8)   return "YUYV8_2X8";		//0x2008
	return NULL;
}

struct raa279972_mbus_code_str {
	__u32 pixelformat;
	__u32 code;
	int bpp;
} raa279972_mbus_code_info[7] = {
	{ V4L2_PIX_FMT_UYVY,  MEDIA_BUS_FMT_UYVY8_2X8,	16 },	//"UYVY", 0x2006 16
	{ V4L2_PIX_FMT_UYVY,  MEDIA_BUS_FMT_UYVY8_1X16,   16 },	//"UYVU", 0x200F 16
	{ V4L2_PIX_FMT_BGR24, MEDIA_BUS_FMT_BGR888_1X24,  24 },	//"BGR3", 0x1013 24
	{ V4L2_PIX_FMT_YUYV,  MEDIA_BUS_FMT_YUYV8_1X16,   16 },	//"YUYV", 0x2011 16
	{ V4L2_PIX_FMT_YUYV,  MEDIA_BUS_FMT_YUYV8_2X8,	16 },	//"YUYV", 0x2008 16
	{ V4L2_PIX_FMT_RGB24, MEDIA_BUS_FMT_RGB888_1X24,  24 }	//"RGB3", 0x100a 24
};

#if 0
static u32 media_bus_code_to_pixelformat(u32 code)
{
	int i;

	for(i=0; i < ARRAY_SIZE(raa279972_mbus_code_info); i++) {
		if(code == raa279972_mbus_code_info[i].code)
			return raa279972_mbus_code_info[i].pixelformat;
	}
	return 0; /* failed ! */
}
#endif

//---bk_pr helper ------------------------------------

/**
 * print mbus format.
 * driver support UYVY8_1X16.
 */
static void bk_pr_mbus_framefmt(
	struct raa279972_state *state,
	const char *func, 
	struct v4l2_mbus_framefmt *mbusformat)
{
	char strings[100];
	char temp[50];

	sprintf(strings,"%dx%d", mbusformat->width, mbusformat->height);

	switch(mbusformat->code) {
	case MEDIA_BUS_FMT_RGB888_1X24:
		strcpy(temp," RGB888_1X24");	/*0x100e*/
		break;
	case MEDIA_BUS_FMT_UYVY8_2X8: 
		strcpy(temp," UYVY8_2X8");		/*0x2006*/
		break;
	case MEDIA_BUS_FMT_UYVY8_1X16: 
		strcpy(temp," UYVY8_1X16");		/*0x200f*/
		break;
	default:
		sprintf(temp," unknown:0x%04x",mbusformat->code);
		break;
	}
	strcat(strings, temp);

	switch(mbusformat->field) {
	case V4L2_FIELD_ANY:
		strcpy(temp," ANY:0");
		break;
	case V4L2_FIELD_NONE:
		strcpy(temp," NONE:1");
		break;
	case V4L2_FIELD_INTERLACED:
		strcpy(temp," INTERLACED:4");
		break;
	case V4L2_FIELD_ALTERNATE:
		strcpy(temp," ALTERNATE:7");
		break;
	case V4L2_FIELD_INTERLACED_TB:
		strcpy(temp," INTERLACED_TB:8");
		break;
	case V4L2_FIELD_INTERLACED_BT:
		strcpy(temp," INTERLACED_BT:9");
		break;
	default:
		sprintf(temp," unknown:%d",mbusformat->field);
		break;
	}
	strcat(strings, temp);

	strcat(strings, " + ");
	sprintf(temp, "input_pad:%d %dLane @%d/%d",
		state->input,
		state->lanes, 
		state->fi.interval.numerator,
		state->fi.interval.denominator);
	strcat(strings, temp);

	bk_pr_debug("%s %s\n",func, strings);
}

/**
 * print 'invalid input' if V4L2 command is invalid on current state->input.
 */
static void bk_pr_invalid_input(struct raa279972_state *state, const char *func)
{
	if(state->input == RAA279972_PORT_AHD) {
		bk_pr_debug("Invalid AHD cmd on %s\n",func);
		bk_pr_debug("  execute v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'\n");
	}
	else {
		bk_pr_debug("Invalid AFE cmd on %s\n",func);
		bk_pr_debug("  execute v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'\n");
	}
}

/**
 * print vid info
 *
 * return 0: success, other:failed
 * vid.source = <1>;	0:ISP 1:HDMI 2:AHD(Camera wo CCH)
 * vid.media = <2>;	 0:DVP 1:BT656 2:MIPI_RX 
 * vid.format = <4>;	0:720P30 1:720P60 2:1080P30 3:720P59 
 */
static int bk_pr_vid_info(struct raa279972_state *state, const char *func, int info_msg)
{
	char strings[100];
	char temp[50];

	sprintf(strings," %d,%d,%d ",
		state->vid_source, state->vid_media, state->vid_format);
	switch(state->vid_source) {
	case 0: strcat(strings, "ISP"); break;
	case 1: strcat(strings, "HDMI"); break;
	case 2: strcat(strings, "AHD"); break;
	default: strcat(strings, "Unknown"); break;
	}
	strcat(strings, "+");
	switch(state->vid_media) {
	case 0: strcat(strings, "DVP"); break;
	case 1: strcat(strings, "BT656"); break;
	case 2: strcat(strings, "MIPIRX"); break;
	default: strcat(strings, "Unknown"); break;
	}
	strcat(strings, "+");
	switch(state->vid_format) {
	case 0: strcat(strings, "720P30_37M"); break;
	case 1: strcat(strings, "720P60"); break;
	case 2: strcat(strings, "1080P30"); break;
	case 3: strcat(strings, "720P59.94"); break;
	case 4: strcat(strings, "720P30_74M"); break;
	case 5: strcat(strings, "480I"); break;
	case 6: strcat(strings, "576I"); break;
	case 7: strcat(strings, "480P"); break;
	case 8: strcat(strings, "576P"); break;
	case 9: strcat(strings, "VGA"); break;
	default: strcat(strings, "Unknown"); break;
	}
	sprintf(temp," input:%d lane:%d",state->input, state->lanes);
	strcat(strings, temp);
	if(info_msg)
		bk_pr_info("%s %s \n", func, strings);
	else
		bk_pr_debug("%s %s \n", func, strings);

	if(state->vid_source == 0 && state->vid_format != 0) {
		bk_pr_err("%s Err ISP support only 720P30\n", func);
		return 1;
	}		
	if(state->vid_source == 1 && state->vid_media == 0) {
		bk_pr_err("%s Err HDMI does not support DVP\n", func);
		return 2;
	}
	if(state->vid_source == 2 && state->vid_format != 0) {
		bk_pr_err("%s Err AHD support only 720P30\n", func);
		return 1;
	}		

	return 0;
}

/**
 * convert interval format 
 *	1001/30000 = 29.97002997 => 100/2997
 *	1001/60000 = 59.94005994 => 100/5994
 */
static void raa279972_convert_interval_100(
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



/*---------------------------------------------------------------------------
 * HW Interface
 *---------------------------------------------------------------------------*/

/**
 * I2C read & write -------------------------------------------------
 *
 *		  min	 Max								Timeout
 *		  ---	 ---								-------
 * I2C	  none	100k(STD),400k(Fast) 2M(HighSpeed)	none
 * SMBus  10kHz 100kHz								35ms
 *
 * @see I2C speed is &i2c4 { ..clock-frequency = <400000>; ..} on DTB
 */
 
//-------------------------------------------------------------------
// I2C command for Host itself
//-------------------------------------------------------------------
 
/**
 * I2C Write command for Host(RAA279972) itself.
 */
static int WriteTW88(struct i2c_client *client, u8 reg, u8 value)
{
	u8 data[2] = { reg, value };
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	ret = i2c_master_send(client, data, 2);
	if(ret == 2)
		return 0;
#ifdef DO_I2C_RETRY_ROUTINE
	bk_pr_debug("%s Warn i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);
	ret = i2c_master_send(client, data, 2);
	if(ret == 2)
		return 0;

	bk_pr_debug("%s Warn2 i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);
	ret2 = i2c_smbus_write_byte_data(client, reg, value);
	if(ret2 == 0)
		return 0;
	bk_pr_err("%s Err smbus write [%x]=%x ret:%d\n", __func__, reg, value, ret2);
#else
	bk_pr_err("%s Err i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);
#endif
	return ret < 0 ? ret : -EIO; /* return i2c error no */
}

#if 0
/**
 * WriteTW88 with U16 data
 */
static int WriteTW88W(struct i2c_client *client, u8 reg, u16 value)
{
	u8 data[3];
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	data[0] = reg;
	data[1] = value >> 8;
	data[2] = value;
	ret = i2c_master_send(client, data, 3);
	if(ret == 3)
		return 0;
#ifdef DO_I2C_RETRY_ROUTINE
	bk_pr_debug("%s Warn i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);
	ret = i2c_master_send(client, data, 3);
	if(ret == 3)
		return 0; 

	bk_pr_debug("%s Warn2 i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);
	ret2 = i2c_smbus_write_word_data(client, reg, value);
	if(ret2==0)
		return 0;
	bk_pr_err("%s Err smbus write [%x]=%x ret:%d\n", __func__, reg, value, ret2);
#else
	bk_pr_err("%s Err i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);
#endif
	return ret < 0 ? ret : -EIO; /* return i2c error no */
}

/**
 * download reg_value table; { reg, value }
 */
static int WriteTW88S(struct i2c_client *client, struct reg_value *config, int size)
{
	int i;
	int ret;

	for(i=0; i < size; i++) {
		ret = WriteTW88(client, config[i].reg, config[i].value);
		if(ret)
			return ret;
	}
	return 0;
}
#endif

/**
 * download array table
 *
 * first pair is "I2C_ID_9972, 0".
 * repeate  "reg, value", "reg, value",...
 * last pair is "0xFF,0xFF".
 */
static int WriteTW88_array(struct i2c_client *client, const u8 *array)
{
	const u8 *p = array;
	u8 data[2];
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	data[0] = *p++;
	data[1] = *p++;
	if(data[0] != I2C_ID_9972 || data[1] != 0) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	while(1) {
		data[0] = *p++;
		data[1] = *p++;
		if(data[0]==0xFF && data[1]==0xFF)
			break;

		ret = i2c_master_send(client, data, 2);
		if (ret < 2) {
#ifdef DO_I2C_RETRY_ROUTINE
			bk_pr_debug("%s Warn i2c send [%x]=%x ret:%d\n",
			__func__, data[0], data[1], ret);
			/* retry */
			ret = i2c_master_send(client, data, 2);
			if (ret < 2) {
				bk_pr_debug("%s Warn2 i2c send [%x]=%x ret:%d\n", 
					__func__, data[0], data[1], ret);
				/* try smbus */
				ret2 = i2c_smbus_write_byte_data(client, data[0], data[1]);
				if(ret2) {
					bk_pr_err("%s Err smbus write [%x]=%x ret:%d\n",
						__func__, data[0], data[1], ret2);

					return ret < 0 ? ret : -EIO; /* return i2c error no */
				}
			}
#else
			bk_pr_err("%s Err i2c send [%x]=%x ret:%d\n", 
				__func__, data[0], data[1], ret);

			return ret < 0 ? ret : -EIO; /* return i2c error no */
#endif
		}
		if(p == NULL)
			break;
	}
	return 0;
}

/**
 * I2C Read command for Host(RAA279972) itself.
 */
static int ReadTW88(struct i2c_client *client, u8 reg, volatile u8 *val)
{
	u8 data[1] = { reg };
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	ret = i2c_master_send(client, data, 1);
	if (ret < 1) {
#ifdef DO_I2C_RETRY_ROUTINE
		bk_pr_debug("%s Warn i2c send [%x] ret:%d\n", __func__, reg, ret);
		goto Retry;
#else
		bk_pr_err("%s Err i2c send [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
#endif
	}
	ret = i2c_master_recv(client, (u8 *)val, 1);
	if (ret < 1) {
#ifdef DO_I2C_RETRY_ROUTINE
		bk_pr_debug("%s Warn i2c recv [%x] ret:%d\n", __func__, reg, ret);
		goto Retry;
#else
		bk_pr_err("%s Err i2c recv [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
#endif
	}
	return 0;

#ifdef DO_I2C_RETRY_ROUTINE
Retry:
	ret = i2c_master_send(client, data, 1);
	if (ret < 1) {
		bk_pr_debug("%s Warn2 i2c send [%x] ret:%d\n", __func__, reg, ret);
		goto Retry_smbus;
	}
	ret = i2c_master_recv(client, (u8 *)val, 1);
	if (ret < 1) {
		bk_pr_debug("%s Warn2 i2c recv [%x] ret:%d\n", __func__, reg, ret);
		goto Retry_smbus;
	}
	return 0;

Retry_smbus:
	ret2 = i2c_smbus_read_byte_data(client, reg);
	if(ret2 < 0) {
		bk_pr_err("%s Err smbus read [%x] ret:%d\n", __func__, reg, ret2);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
	}
	*val = (u8)ret2;
	return 0;
#endif
}

/**
 * ReadTW88 with U16 data
 */
static int ReadTW88W(struct i2c_client *client, u8 reg, u16 *val)
{
	unsigned char data[2] = { reg };
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	ret = i2c_master_send(client, data, 1);
	if (ret < 1) {
#ifdef DO_I2C_RETRY_ROUTINE
		bk_pr_debug("%s Warn i2c send [%x] ret:%d\n", __func__, reg, ret);
		goto Retry;
#else
		bk_pr_err("%s Err i2c send [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
#endif
	}
	ret = i2c_master_recv(client, data, 2);
	if (ret < 2) {
#ifdef DO_I2C_RETRY_ROUTINE
		bk_pr_debug("%s Warn i2c recv [%x] ret:%d\n", __func__, reg, ret);
		goto Retry;
#else
		bk_pr_err("%s Err i2c recv [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */  
#endif
	}
	*val = data[0];
	*val <<= 8;
	*val |= data[1];
	return 0;

#ifdef DO_I2C_RETRY_ROUTINE
Retry:
	ret = i2c_master_send(client, data, 1);
	if (ret < 1) {
		bk_pr_debug("%s Warn2 i2c send [%x] ret:%d\n", __func__, reg, ret);
		goto Retry_smbus;
	}
	ret = i2c_master_recv(client, data, 2);
	if (ret < 2) {
		bk_pr_debug("%s Warn2 i2c recv [%x] ret:%d\n", __func__, reg, ret);
		goto Retry_smbus;
	}
	*val = data[0];
	*val <<= 8;
	*val |= data[1];
	return 0;

Retry_smbus:
	ret2 = i2c_smbus_read_word_data(client, reg);
	if(ret2 < 0) {
		bk_pr_err("%s Err smbus read [%x] ret:%d\n", __func__, reg, ret2);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
	}
	*val = (u16)ret2;
	return 0;
#endif
}

//-------------------------------------------------------------------
// I2C command for a different I2C ID.
//-------------------------------------------------------------------

/**
 * I2C Write command that use a different I2C ID.
 * Normally for TW8842 Panel.
 *
 * @param client
 * @param i2c_addr  7bit index
 * @param data	
 * @param _nW   number of write bytes(include index and data).
 */
static inline int _WriteI2C(struct i2c_client *client, 
	u16 i2c_addr, u8 *data, u8 _nW)
{
	u16 saved_addr;
	u16 value;
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	saved_addr = client->addr;
	client->addr = i2c_addr;

	if(_nW < 2) {
		bk_pr_err("%s Invalid _nW:%d\n",__func__, _nW);
		return -1;
	}

	ret = i2c_master_send(client, data, _nW);
	if(ret == _nW) {
		client->addr = saved_addr;
		return 0;
	}
#ifdef DO_I2C_RETRY_ROUTINE
	bk_pr_debug("%s Warn i2c send (%x) %02X:%02X... %d->%d\n",
		__func__, i2c_addr << 1, data[0],data[1],  _nW, ret);

	ret = i2c_master_send(client, data, _nW);
	if(ret == _nW) {
		client->addr = saved_addr;
		return 0;
	}

	if(_nW > 3) {
		bk_pr_err("%s Err i2c send (%x) %02X:%02X... %d->%d\n",
			__func__, i2c_addr << 1, data[0],data[1], _nW, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
	}

	bk_pr_debug("%s Warn2 i2c send (%x) %02X:%02X... %d->%d\n",
		__func__, i2c_addr << 1, data[0],data[1], _nW, ret);

	if(_nW == 2) {
		ret2 = i2c_smbus_write_byte_data(client, data[0], data[1]);
		if (ret2 < 0) {
			bk_pr_err("%s Err smbus [%x]=%x ret:%d\n",
				__func__, data[0], data[1], ret2);

			client->addr = saved_addr;
			return ret < 0 ? ret : -EIO;
		}
	}
	if(_nW == 3) {
		value = data[1];
		value <<= 8;
		value |= data[2];
		ret2 = i2c_smbus_write_word_data(client, data[0], value);
		if (ret2 < 0) {
			bk_pr_err("%s Err smbus [%x]=%x ret:%d\n",
				__func__, data[0], value, ret2);

			client->addr = saved_addr;
			return ret < 0 ? ret : -EIO;
		}
	}

	client->addr = saved_addr;
	return 0;
#else
	bk_pr_err("%s Err i2c send (%x) %02X:%02X... %d->%d\n",
		__func__, i2c_addr << 1, data[0],data[1],  _nW, ret);

	client->addr = saved_addr;
	return ret < 0 ? ret : -EIO;
#endif
}

static int WriteI2C(struct i2c_client *client, u16 i2c_addr, u8 idx, u8 value)
{
	u8 data[2] = { idx, value };
	int ret;

	ret = _WriteI2C(client, i2c_addr, data, 2);
	return ret;
}

#if 0
static int WriteI2CW(struct i2c_client *client, u16 i2c_addr, u8 idx, u16 value)
{
	u8 data[3];
	int ret;

	data[0] = idx;
	data[1] = value >> 8;
	data[2] = value;
	ret = _WriteI2C(client, i2c_addr, data, 3);
	return ret;
}
#endif

/**
 * download array table
 *
 * first pair is "I2C_ID, 0".
 * repeat  "reg, value", "reg, value",...
 * last pair is "0xFF,0xFF".
 */
static int WriteI2C_array(struct i2c_client *client, const u8 *array)
{
	const u8 *p = array;
	u16 i2c_addr;
	u8 data[2];
	int ret;

	i2c_addr = *p++;
	data[1]  = *p++;
	if(data[1]) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}		
	while(1) {
		data[0] = *p++;
		data[1] = *p++;
		if(data[0] == 0xFF && data[1] == 0xFF)
			break;
			
		ret = _WriteI2C(client, i2c_addr, data, 2);
		if(ret) {
			bk_pr_err("%s Err (%x) [%x]=%x\n",__func__, i2c_addr << 1, data[0],data[1]); 
			return ret;
		}
		if(p == NULL)
			break;
	}
	return 0;
}

/**
 * I2C Read command that use a different I2C ID.
 * Normally for TW8842 Panel (and CCH).
 *
 * @param client
 * @param i2c_addr  7bit index
 * @param idx	
 * @param _nW   number of index bytes(1 for 8bit index, 2 for 16bit index).
 * @param data	
 * @param _nW   number of read bytes(1,2, or 4).
 *
 */
static inline int _ReadI2C(struct i2c_client *client, 
	u16 i2c_addr, u8 *idx, u8 _nW,  u8 *data, u8 _nR)
{
	u16 saved_addr;
	int ret;
#ifdef DO_I2C_RETRY_ROUTINE
	int ret2;
#endif

	saved_addr = client->addr;
	client->addr = i2c_addr;

	ret = i2c_master_send(client, idx, _nW);
	if (ret < _nW) {
#ifdef DO_I2C_RETRY_ROUTINE
		bk_pr_debug("%s Warn i2c send (%x) %02X %d->%d\n",
			__func__, i2c_addr << 1, data[0], _nW, ret);
		goto Retry;
#else
		bk_pr_err("%s Err i2c send (%x) %02X %d->%d\n", 
			__func__, i2c_addr << 1, data[0], _nW, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
#endif
	}
	ret = i2c_master_recv(client, data, _nR);
	if (ret < _nR) {
#ifdef DO_I2C_RETRY_ROUTINE
		bk_pr_debug("%s Warn i2c recv (%x) %02X %d->%d\n",
			__func__, i2c_addr << 1, data[0], _nR, ret);
		goto Retry;
#else
		bk_pr_err("%s Err i2c recv (%x) %02X %d->%d\n",
			__func__, i2c_addr << 1, data[0], _nR, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
#endif
	}

	client->addr = saved_addr;
	return 0;
	
#ifdef DO_I2C_RETRY_ROUTINE
Retry:
	ret = i2c_master_send(client, idx, _nW);
	if (ret < _nW) {
		if(_nW == 1 && _nR <= 2) {
			bk_pr_debug("%s Warn2 i2c send (%x) %02X %d->%d\n", 
				__func__, i2c_addr << 1, data[0], _nW, ret);
			goto Retry_smbus;
		}
		bk_pr_err("%s Err i2c send (%x) %02X %d->%d\n",
			__func__, i2c_addr << 1, data[0], _nW, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
	}
	ret = i2c_master_recv(client, data, _nR);
	if (ret < _nR) {
		if(_nW == 1 && _nR <= 2) {
			bk_pr_debug("%s Err i2c recv (%x) %02X %d->%d\n",
				__func__, i2c_addr << 1, data[1], _nR, ret);
			goto Retry_smbus;
		}
		bk_pr_err("%s Err i2c recv (%x) %02X %d->%d\n", 
			__func__, i2c_addr << 1, data[1], _nR, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
	}
	client->addr = saved_addr;
	return 0;

Retry_smbus:
	if(_nR == 1) {
		ret2 = i2c_smbus_read_byte_data(client, *idx);
		if(ret2 < 0) {
			bk_pr_err("%s Err smbus read [%x] ret:%d\n", __func__, *idx, ret2);
			client->addr = saved_addr;
			return ret < 0 ? ret : -EIO; /* return i2c error no */
		}
		*data = (u8)ret2;
		client->addr = saved_addr;
		return 0;
	}

	ret2 = i2c_smbus_read_word_data(client, *idx);
	if(ret2 < 0) {
		bk_pr_err("%s Err smbus read [%x] ret:%d\n", __func__, *idx, ret2);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO; /* return i2c error no */
	}
	data[0] = (u8)(ret2 >> 8);
	data[1] = (u8)ret2;
	client->addr = saved_addr;
	return 0;
#endif
}

static int ReadI2C(struct i2c_client *client, u16 i2c_addr, u8 idx, u8 *value)
{
	int ret;

	ret = _ReadI2C(client, i2c_addr, &idx,1, value,1);
	return ret;
}

#if 0
static int ReadI2CW(struct i2c_client *client, u16 i2c_addr, u8 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadI2C(client, i2c_addr, &idx,1, data,2);
	
	*value = data[0];
	*value <<= 8;
	*value |= data[1];

	return ret;
}
#endif

/**
 * =============================================================================
 * ControlChannel
 * =============================================================================
 * Initialation
 * ------------
 * step1. set CCH config registers.
 * step2. set Remote_ID and ALIAS_ID at R400~R405.
 * step3. set GPO mode to init CCH.
 * step4. Read ReadOnly register to confirm the connection.
 * step5. Download the register value to initialize the remote device. 
 *
 * Write Command
 * ------------
 *  use ALIAS_ID.
 *  max 8 bytes include the index.
 *  step1. _WriteI2C().
 *  step2. raa279972_cch_check_WrStatus().
 *	  step2.1 wait if vblank flag was on.
 *	  step2.2 read the write status register.(R430)
 *	  step2.3 check the Write Done flag on IRQ register(R011[0]).
 *			  If fail, clear IRQ flag.
 *	  step2.4 check the write status register.
 *  step3. If fail, retry step1, step2.
 *
 * Read Command
 * ------------
 *  use REMOTE_I2C_ID.
 *  max 8 bytes.
 *  step1. clear IRQ.
 *  step2. set remote_idx, remote_i2c_id.
 *  step3. set number of read with a command start flag.
 *  step4. check the Read Done flag on IRQ register. (R011[1])
 *  step5. check the read status register. (R431[2:0])
 *  step6. If fail, retry step1 to step5.
 *  step7. Read the data from R432,..R439.
 *
 */
#define CC_RETRY	10
static int raa279972_cch_check_WrStatus(struct raa279972_state *state, u16 remote_alias_id);

//-------------------------------------------------------------------
// I2C command for CCH
//-------------------------------------------------------------------

/**
 * ControlChannel Write Command.
 * Need ALIAS_ID.
 *
 * @param state
 * @param remote_alias_id
 * @param idx
 * @param value
 */
static int WriteCC(struct raa279972_state *state, 
	u16 remote_alias_id, u8 idx, u8 value)
{
	struct i2c_client *client = state->client;
	u8 data[2] = { idx, value };
	int retry;
	int ret;

	if(state->is_dummy || state->cch == 0)
		return 0;
	
	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteI2C(client, remote_alias_id, data, 2);
		if(ret) {
			bk_pr_debug("%s Warn _WriteI2C (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		ret = raa279972_cch_check_WrStatus(state, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		break;
	} 
	if(retry == CC_RETRY)
		bk_pr_err("%s Err (%02X) [%x]=%x\n",__func__, remote_alias_id, idx, value);
	return ret;
}

#if 0
static int WriteCCW(struct raa279972_state *state, u16 remote_alias_id, u8 idx, u16 value)
{
	struct i2c_client *client = state->client;
	u8 data[3];
	int retry;
	int ret;

	if(state->is_dummy || state->cch == 0)
		return 0;	

	data[0] = idx;
	data[1] = value >> 8;
	data[2] = value;
	
	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteI2C(client, remote_alias_id, data, 3);
		if(ret) {
			bk_pr_debug("%s Warn _WriteI2C (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		ret = raa279972_cch_check_WrStatus(state, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_err("%s Err (%02X) [%x]=%x\n",__func__, remote_alias_id, idx, value);

	return ret;
}
#endif

static int WriteCC_21LE(struct raa279972_state *state, 
	u16 remote_alias_id, u16 idx, u8 value)
{
	struct i2c_client *client = state->client;
	u8 data[3];
	int retry;
	int ret;

	if(state->is_dummy || state->cch == 0)
		return 0;
	
	data[0] = idx >> 8;
	data[1] = idx;
	data[2] = value;

	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteI2C(client, remote_alias_id, data, 3);
		if(ret) {
			bk_pr_debug("%s Warn _WriteI2C (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		ret = raa279972_cch_check_WrStatus(state, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_err("%s Err (%02X) [%x]=%x\n",__func__, remote_alias_id, idx, value);

	return ret;
}

static int WriteCC_22LE(struct raa279972_state *state,
	u16 remote_alias_id, u16 idx, u16 value)
{
	struct i2c_client *client = state->client;
	u8 data[4];
	int retry;
	int ret;

	if(state->is_dummy || state->cch == 0)
		return 0;

	data[0] = idx >> 8;
	data[1] = idx;
	data[2] = value >> 8;
	data[3] = value;

	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteI2C(client, remote_alias_id, data, 4);
		if(ret) {
			bk_pr_debug("%s Warn _WriteI2C (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		ret = raa279972_cch_check_WrStatus(state, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_err("%s Err (%02X) [%x]=%x\n",__func__, remote_alias_id, idx, value);

	return ret;
}

/*
 BigEndian		0xABCD  -> 0xAB 0xCD
 LittleEndian	0xABCD  -> 0xCD 0xAB
*/
static int WriteCC_24LE(struct raa279972_state *state, 
	u16 remote_alias_id, u16 idx, u32 value)
{
	struct i2c_client *client = state->client;
	u8 data[6];  
	int retry;
	int ret;

	if(state->is_dummy || state->cch == 0)
		return 0;

	data[0] = idx >> 8;
	data[1] = idx;
	data[2] = value >> 24;
	data[3] = value >> 16;
	data[4] = value >> 8;
	data[5] = value;

	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteI2C(client, remote_alias_id, data, 6);
		if(ret) {
			bk_pr_debug("%s Warn _WriteI2C (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		ret = raa279972_cch_check_WrStatus(state, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, remote_alias_id, retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_err("%s Err (%02X) [%x]=%x\n",__func__, remote_alias_id, idx, value);

	return ret;
}

#if 0
static int WriteCCS(struct raa279972_state *state, struct reg_value *config, int size)
{
	int i;
	int ret;
	u16 remote_alias_id;
	u8 idx, data;

	if(state->is_dummy || state->cch == 0)
		return 0;

	remote_alias_id = config[0].reg;
	if(config[0].value) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	for(i=1; i < size; i++) {
		idx = config[i].reg;
		data = config[i].value;
		if(idx == 0xFF && data == 0xFF)
			break;

		ret = WriteCC(state, remote_alias_id, idx, data);
		if(ret) {
			bk_pr_err("%s Err (%02x) [%02x]=%02x\n",
				__func__, remote_alias_id, idx,data);
			return ret;
		}
	}
	return 0;
}
#endif

static int WriteCC_array(struct raa279972_state *state, const u8 *array)
{
	const u8 *p = array;
	u16 remote_alias_id;
	u8 idx, data;
	int ret;

	if(state->is_dummy || state->cch == 0) {
		bk_pr_err("%s Err %d\n",__func__, __LINE__);
		return 0;
	}

	if(p == NULL) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	remote_alias_id = *p++;
	data			= *p++;
	if(data) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	while(1) {
		if(p == NULL)
			break;

		idx  = *p++;
		data = *p++;
		if(idx==0xFF && data==0xFF)
			break;

		ret = WriteCC(state, remote_alias_id, idx, data);
		if(ret) {
			bk_pr_err("%s Err (%02x) [%02x]=%02x\n",
				__func__, remote_alias_id, idx,data);
			return ret;
		}
		//bk_pr_err("%s %x [%x]=%x\n",__func__, remote_alias_id, idx, data);
	}
	return 0;
}

static int WriteCC_multi_array(struct raa279972_state *state,
	const struct multi_i2c_array_str *array)
{
	const struct multi_i2c_array_str *p = array;
	u16 remote_alias_id;
	int ret;

	if(state->is_dummy || state->cch == 0)
		return 0;
	
	if(p == NULL || p->mode == 0) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 0;
	}

	remote_alias_id = p->idx;

	while(1) {
		p++;
		if(p == NULL || p->mode == 0)
			break;

		if(p->mode == 22) {
			ret = WriteCC_22LE(state, remote_alias_id, 
					p->idx, (u16)p->value);
			if(ret)					
				bk_pr_err("%s Err (%02x) [%04x]=%04x\n",
					__func__, remote_alias_id, p->idx, (u16)p->value);
		}
		else if(p->mode==24) {
			ret = WriteCC_24LE(state, remote_alias_id, 
					p->idx, p->value);
			if(ret)
				bk_pr_err("%s Err (%02x) [%04x]=%08lx\n",
					__func__, remote_alias_id, p->idx, p->value);
		}
		else {
			ret = WriteCC(state, remote_alias_id, 
					(u8)p->idx, (u8)p->value);
			if(ret)
				bk_pr_err("%s Err (%02x) [%02x]=%02x\n",
					__func__, remote_alias_id, (u8)p->idx, (u8)p->value);
		}
		if(ret)
			return ret;
	}
	return 0;
}

/**
 * Read CC
 * @param state
 * @param remote_i2c_id, not ALIAS ID.
 * @param remote_idx
 * @param nW		1:8bit_mode, 2:16bit_mode
 * @param *value	buffer pointer
 * @param nR		number of read
 *
 *  R011[]	  IRQ. write 1 to clear IRQ
 *  R011[1]	 IRQ2_1
 *			  Set when I2C remote read status(Done bit) is available, 
 *			  host can then read back the status and data from CCH registers
 *
 *  R408[]	  remote idx MSB
 *  R409[]	  remote idx LSB
 *  R40A[]	  remote i2c_id
 *  R40B[3]	  Read Command trigger
 *  R40B[2:0]   (read bytes - 1)
 *
 *  R411[3:0]   Byte count of Preamble
 *
 *  R431[]	  status of I2C read request command
 *			  [3] Busy 0:Idle, 1:Busy
 *			  [2] CRC
 *			  [1] Timeout. No ACK packet within Ack Window
 *			  [0] Done. CRC and Timeout are valid only when Done==1.
 *  R432[]	  RDATA0
 *  ...		 ...
 *  R439[]	  RDATA7
 *
 */
static int _ReadCC(struct raa279972_state *state, u8 remote_i2c_id,
	u16 remote_idx,int nW, u8 *value, int nR)
{
	struct i2c_client *client = state->client;
	volatile u8 status, irq;
	u8 page;
	int i, retry;

	if(state->is_dummy || state->cch == 0)
		return 0;

	if(nR > 8)
		nR = 8;
 
	ReadTW88(client, 0xff, &page);

	for(retry = 0; retry < CC_RETRY; retry++) {
		/* clear IRQ */
		WriteTW88(client, 0xFF, 0x00);
		WriteTW88(client, 0x11, 0xFF);

		/* set remote_id, idx, and read_byte */
		WriteTW88(client, 0xFF, 0x04);
		if(nW > 1) {
			WriteTW88(client, 0x08, remote_idx);
			WriteTW88(client, 0x09, remote_idx >> 8);
		}
		else {
			WriteTW88(client, 0x09, remote_idx);
		}
		WriteTW88(client, 0x0A, remote_i2c_id);
		WriteTW88(client, 0x0B, 0x08 | (nR - 1));

		/* Check R011[1]. Max 100mS */
		WriteTW88(client, 0xFF, 0x00);
		for(i=0; i < 100; i++) {
			ReadTW88(client, 0x11, &irq);
			if(irq & 0x02)
				break;
			usleep_range(1000, 1100);
		}
		if(i == 100) {
			WriteTW88(client, 0xFF, 0x04);
			ReadTW88(client, 0x31, &status);
			bk_pr_err("_ReadCC IRQ Err (%x) [%x] irq:%x status:%02x\n",
				remote_i2c_id, remote_idx, irq, status);
			WriteTW88(client, 0xff, page);
			return -1;
		}

		/* Check R431[0] Done flag, and R431[2:1] */
		WriteTW88(client, 0xFF, 0x04);
		ReadTW88(client, 0x31, &status);
		if ((status & 0x07) == 0x01)
			break;
		bk_pr_debug("%s (%02X) [%x] %d:%d rStatus %x\n", __func__,
			remote_i2c_id, remote_idx,
			retry,i,status);
	}
	/* read data om R432,... */
	for (i=0; i < nR; i++)
		ReadTW88(client, 0x32+i, value++);

	if (retry == CC_RETRY) {
		bk_pr_err("_ReadCC Err (%x) [%x] rStatus:%02x\n", 
			remote_i2c_id, remote_idx, status);
		WriteTW88(client, 0xff, page);
		return -1;
	}

	WriteTW88(client, 0xff, page);

	return 0;
}

static int ReadCC(struct raa279972_state *state, u8 remote_i2c_id, u8 idx, u8 *value)
{
	int ret;

	ret = _ReadCC(state, remote_i2c_id, (u16)idx,1, (u8 *)value,1);
	if(ret)
		return ret;

	return 0;
}

static int ReadCCW(struct raa279972_state *state, u8 remote_i2c_id, u8 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadCC(state, remote_i2c_id, (u16)idx,1, data,2);
	if(ret)
		return ret;

	*value  = data[0]; *value <<= 8;
	*value |= data[1];
	return 0;
}

static int ReadCC_12LE(struct raa279972_state *state, u8 remote_i2c_id, u8 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadCC(state, remote_i2c_id, idx,1, data,2);
	if(ret)
		return ret;

	*value  = data[1]; *value <<= 8;
	*value |= data[0];
	return 0;
}

static int ReadCCDW(struct raa279972_state *state, u8 remote_i2c_id, u8 idx, u32 *value)
{
	u8 data[4];
	int ret;

	ret = _ReadCC(state, remote_i2c_id, (u16)idx,1, data,4);
	if(ret)
		return ret;
	
	*value  = data[0]; *value <<= 8;
	*value |= data[1]; *value <<= 8;
	*value |= data[2]; *value <<= 8;
	*value |= data[3];
	return 0;
}

static int ReadCC_22(struct raa279972_state *state, u8 remote_i2c_id, u16 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadCC(state, remote_i2c_id, idx,2, data,2);
	if(ret)
		return ret;

	*value  = data[0]; *value <<= 8;
	*value |= data[1];
	return 0;
}

static int ReadCC_24(struct raa279972_state *state, u8 remote_i2c_id, u16 idx, u32 *value)
{
	u8 data[4];
	int ret;

	ret = _ReadCC(state, remote_i2c_id, idx,2, data,4);
	if(ret)
		return ret;

	*value  = data[0]; *value <<= 8;
	*value |= data[1]; *value <<= 8;
	*value |= data[2]; *value <<= 8;
	*value |= data[3];
	return 0;
}

//============================
// DUMP
//============================ 

/**
 * dump registers
 */
static void DumpTW88Page(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 data[16];
	int i, j;

	if(state->is_dummy || state->debug == 0)
		return;
	
	for(i=0; i < 16; i++) {
		for(j=0; j < 16; j++)
			ReadTW88(client, i*16+j, (volatile u8 *)&data[j]); 

		bk_pr_debug("%02X: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
		i << 4, 
		data[0],data[1],data[2],data[3],data[4],data[5],data[6],data[7],
		data[8],data[9],data[10],data[11],data[12],data[13],data[14],data[15]);
	}
}

static void DumpI2CPage(struct raa279972_state *state, u16 i2c_addr)
{
	struct i2c_client *client = state->client;
	u8 data[16];
	int i, j;

	if(state->is_dummy || state->debug == 0)
		return;
	
	for(i=0; i < 16; i++) {
		for(j=0; j < 16; j++)
			ReadI2C(client, i2c_addr, i*16+j, &data[j]);
					  
		bk_pr_debug("%02X: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
		i << 4,
		data[0],data[1],data[2],data[3],data[4],data[5],data[6],data[7],
		data[8],data[9],data[10],data[11],data[12],data[13],data[14],data[15]);
	}
}

static int DumpCCPage(struct raa279972_state *state, u16 i2c_addr)
{
	u8 data[16];
	int i, j;
	int ret;

	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;
	
	for(i=0; i < 16; i++) {
		for(j=0; j < 2; j++) {
			ret = _ReadCC(state, i2c_addr, (u16)(i*16+j*8),1,  &data[j*8],8);
			if(ret) {
				bk_pr_err("%s Fail _ReadCC at 0x%02X\n",__func__, i*16+j*8);
				return -1;
			}
		}
		bk_pr_debug("%02X: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
		i << 4, 
		data[0],data[1],data[2],data[3],data[4],data[5],data[6],data[7],
		data[8],data[9],data[10],data[11],data[12],data[13],data[14],data[15]);

	}
	return 0;
}

/**
 * use idx on the write_arry
 *
 * p->mode 22	index:2bytes data:2bytes
 *		 24	index:2bytes data:4bytes
 *		 else index:1byte  data:1byte
 */ 
static int DumpCC_multi_array(struct raa279972_state *state,
	const struct multi_i2c_array_str *array)
{
	const struct multi_i2c_array_str *p = array;
	u16 remote_id;
	u8 data[4];
	u32 value;
	int ret;

	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;
	
	if(p == NULL || p->mode == 0) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 0;
	}

	remote_id = p->idx;

	while(1) {
		p++;
		if(p == NULL || p->mode == 0)
			break;

		if(p->mode == 22) {
			ret = ReadCC_22(state, remote_id, p->idx, (u16 *)&value);
			if(ret) {
				bk_pr_err("%s Err ID:%x mode:%d idx:%x\n", __func__, 
					remote_id, p->mode, p->idx);
				return ret;
			}
			bk_pr_debug("\t%04X=%04X\n",p->idx, (u16)value);
		}
		else if(p->mode==24) {
			ret = ReadCC_24(state, remote_id, p->idx, &value);
			if(ret) {
				bk_pr_err("%s Err ID:%x mode:%d idx:%x\n", __func__,
					remote_id, p->mode, p->idx);
				return ret;
			}
			bk_pr_debug("\t%04X=%08X\n",p->idx, value);
		}
		else {
			ret = ReadCC(state, remote_id, (u8)p->idx, data);
			if(ret) {
				bk_pr_err("%s Err ID:%x mode:%d idx:%x\n", __func__, 
					remote_id, p->mode, p->idx);
				return ret;
			}			
			bk_pr_debug("\t%02X=%02X\n",(u8)p->idx, data[0]);
		}
	}
	return 0;
}

static int DumpRegisters(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;
	int i;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;

	/* 9972 */
	ReadTW88(client, 0xff, &page);
	for(i=0; i <= 4; i++) {
		WriteTW88(client, 0xff, (u8)i);
		bk_pr_debug("9972 ---page:%d---", i);
		DumpTW88Page(state);
	}
	WriteTW88(client, 0xff, page);

	/* 8842 */
	if(state->panel) {
		ReadI2C(client, I2C_ID_8842, 0xff, &page);
		for(i=0; i <= 6; i++) {
			WriteI2C(client, I2C_ID_8842, 0xff, (u8)i);
			bk_pr_debug("8842 ---page:%d---", i);
			DumpI2CPage(state, I2C_ID_8842);
		}
		WriteI2C(client, I2C_ID_8842, 0xff, page);
	}

	if(state->cch == 0)
		return 0;

	if(state->vid_source == 2)
		//AHD does not support CCH. it also has state->cch=0.
		return 0;


	/* 9971 */
	ret = ReadCC(state, ALIAS_ID_9971, 0xff, &page);
	if(ret) {
		bk_pr_err("%s:%d Err\n",__func__,__LINE__);
		return -1;
	}
	for(i=0; i < 1; i++) {
		WriteCC(state, ALIAS_ID_9971, 0xff, (u8)i);
		bk_pr_debug("9971 ---page:%d---", i);
		ret = DumpCCPage(state, ALIAS_ID_9971);
		if(ret) {
			bk_pr_err("%s:%d Err\n",__func__,__LINE__);
			return -1;
		}
	}
	WriteCC(state, ALIAS_ID_9971, 0xff, page);

	
	if(state->vid_source) {
		/* SIL9135 */
		bk_pr_debug("SIL 9136 ------");
		ret = DumpCCPage(state, ALIAS_ID_SIL9135);
		if(ret) {
			bk_pr_err("%s:%d Err\n",__func__,__LINE__);
			return -1;
		}
		if(state->vid_media == 2) {
			/* TC358748 */
			bk_pr_debug("TC358748 ------");
			switch(state->vid_format) {
			case AHD_VIDEO_ID_1280X720P30_37M:
				ret = DumpCC_multi_array(state, TC358748_720p30_37M);
				break;
			case AHD_VIDEO_ID_1280X720P60:
				ret = DumpCC_multi_array(state, TC358748_720p60);
				break;
			case AHD_VIDEO_ID_1920X1080P30:
				ret = DumpCC_multi_array(state, TC358748_1080p30);
				break;
			case AHD_VIDEO_ID_1280X720P59_94:
				ret = DumpCC_multi_array(state, TC358748_720p60);
				break;
			case AHD_VIDEO_ID_1280X720P30_74M:
				ret = DumpCC_multi_array(state, TC358748_720p30_74M);
				break;  
			case AHD_VIDEO_ID_720X480I60: /* BKTODO */
			case AHD_VIDEO_ID_720X576I50:
			case AHD_VIDEO_ID_720X480P60:
			case AHD_VIDEO_ID_720X576P50:
			case AHD_VIDEO_ID_640X480P60:
			default:
				ret = DumpCC_multi_array(state, TC358748_720p60);
				break;
			}
			if(ret) {
				bk_pr_err("%s:%d Err\n",__func__,__LINE__);
				return -1;
			}
		}
	}
	return 0;
}

//===============================================================
// HW routines
//===============================================================

/**
 * RAA279972 ---------------------------------------------
 */

/**
 * ----------Page0---------------------------------------------------
 */

/**
 * read ID & enable is_dummy if failed
 * @see R000[] device_ID 0x72
 * @see R001[] revision_ID 0x00
 */
static int raa279972_check_chip_id(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 id, rev;
	int ret;

	if(state->is_dummy) {
		pr_info("Renesas raa279972 dummy driver\n");
		return 0;
	}

	ret = WriteTW88(client, 0xFF, 0);
	if(ret) {
		bk_pr_debug("%s:%d Err\n",__func__,__LINE__);
		goto SOMETHING_WRONG;
	}		
	ret = ReadTW88(client, 0x00, &id);
	if(ret) {
		bk_pr_debug("%s:%d Err\n",__func__,__LINE__);
		goto SOMETHING_WRONG;
	}
	/* after this, I will not check the return value of WriteTW88() and ReadTW88() */

	if (id != RAA279972_CHIP_ID) {
		bk_pr_warning("raa279972 is not found, chip id R000 = 0x%x.\n", id);
		goto SOMETHING_WRONG;
	}
	ReadTW88(client, 0x01, &rev);
	pr_info("raa279972 id:%2X rev:%2X is found.\n",id, rev);

	return 0;

SOMETHING_WRONG:
	pr_err("raa279972 ***Enable dummy***\n");
	state->is_dummy = 1;
	return 0;
	/* If you do not want dummy, return -ENODEV; */
}

/**
 * software reset
 * @see R002[0] SYS_SW_RSTN	whole chip software reset (active Low)
 */
static int raa279972_sw_reset(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 val, page;

	if(state->is_dummy)
		return 0;

	ReadTW88(client, 0xFF, &page);
	
	WriteTW88(client, 0xff, 0);
	ReadTW88(client, 0x02, (u8 *)&val);
	WriteTW88(client,0x02, val & ~0x01);
	WriteTW88(client,0x02, val |  0x01);

	WriteTW88(client, 0xFF, page);

	return 0; 
}

/**
 * reset MIPITX
 * @see R002[4] MIPITX_SW_RSTN	 MIPITX software reset (active Low).
 *
 * example:
 *	raa279972_mipitx_reset(state, 0);
 *	do something
 *  raa279972_mipitx_reset(state, 1);
 */
static void raa279972_mipitx_reset(struct raa279972_state *state, int flag_set)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return;

	WriteTW88(client, 0xff, 0);
	ReadTW88(client, 0x02, &bTemp);
	if(flag_set)	bTemp |=  0x10;
	else			bTemp &= ~0x10;
	WriteTW88(client, 0x02, bTemp);
}

/**
 * toggle mipitx_reset
 * use when it download 9972 or 9971 table 
 */
static void raa279972_mipitx_reset_onoff(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;
	u8 bTemp;

	if(state->is_dummy)
		return;

	ReadTW88(client, 0xFF, &page);
	WriteTW88(client, 0xff, 0);
	ReadTW88(client, 0x02, &bTemp);
	WriteTW88(client, 0x02, bTemp & ~0x10);
	WriteTW88(client, 0x02, bTemp |  0x10);
	WriteTW88(client, 0xFF, page);
}

/**
 * read 9972 MIPI PLL value
 *
 *
 * R0F0[7:6]	Pmipi   0:1 1:2 2:4 3:8 BCLK = vco / Pmipi.
 * R0F1[4:0]	PLL_P1  P1 value = R+1. PXL = vco / P1 / 2.
 * R0F2[4:0]	PLL_PRE N value = R+1.
 * R0F3[4:0]	PLL_FB  M value = R+1.
 *
 * On 720P30 2Lane
 *  9972 vco:297 pxclk:37 byteclk:37
 */
static int raa279972_mipitx_read_pll(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;
	u8 N,M,P1div,Pmipi;
	u32 vco, pxclk, byteclk;
	volatile u8 bTemp;

	if(state->is_dummy || state->debug == 0)
		return 0;

	ReadTW88(client, 0xFF, &page);

	WriteTW88(client, 0xFF, 0);

	ReadTW88(client, 0xF0, &bTemp);
	bTemp &= 0xC0;
	bTemp >>= 6;
	Pmipi = 1 << bTemp;

	ReadTW88(client, 0xF1, &bTemp);
	bTemp &= 0x1F;
	P1div = bTemp +1;

	ReadTW88(client, 0xF2, &bTemp);
	bTemp &= 0x1F;
	N = bTemp +1;

	ReadTW88(client, 0xF3, &bTemp);
	M = bTemp +1;

	vco = 27 * M / N;
	pxclk = vco / P1div / 2;
	byteclk = vco / Pmipi / 8;

	bk_pr_debugxx("9972 vco:%d pxclk:%d byteclk:%d\n",
		vco, pxclk, byteclk);

	WriteTW88(client, 0xFF, page);
	return 0;
}

/**
 * ----------Page1---------------------------------------------------
 */

/**
 * RAA279972 AFE (Decoder)------------------------------
 */
/**
 * read AFE(CVBS) status
 * @param signal. If NULL, ignore. if VDLOSS, return V4L2_IN_ST_NO_SIGNAL.
 * @param std	 If NULL, ignore. return STD. If signal was NO_SIGNAL, ignore.
 * @see R101[]	DECODER_STATUS
 * @see R11C[]	DECODER STANDARD SELECTION
 */
static int raa279972_afe_status(struct raa279972_state *state, u32 *signal, v4l2_std_id *std)
{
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
	ReadTW88(client, RAA279972_AFE_STATUS_REG, &tmp);
	if(signal) {
		*signal = 0;
		if((tmp & RAA279972_AFE_STATUS_NOSIGNAL_MASK) 
		  != RAA279972_AFE_STATUS_LOCK) {
			*signal = V4L2_IN_ST_NO_SIGNAL;
			pr_debug("%s NO_SIGNAL\n",__func__);
		}
	}
	if (!std)
		return 0;

	ReadTW88(client, RAA279972_AFE_STD_REG, &tmp);
	tmp &= RAA279972_AFE_STD_MASK;
	if(tmp == RAA279972_AFE_STD_PAL 
	|| tmp == RAA279972_AFE_STD_SECAM 
	|| tmp == RAA279972_AFE_STD_PAL_CN) {
		bk_pr_debug("%s PAL\n",__func__);
		*std = V4L2_STD_PAL;
	}
	else if(tmp == RAA279972_AFE_STD_INVALID) {
		pr_debug("%s InvalidSTD\n",__func__);
		*std = V4L2_STD_UNKNOWN;
	} else {
		bk_pr_debug("%s NTSC\n",__func__);
		*std = V4L2_STD_NTSC;
	}

	return 0;
}

/**
 * wait Locked signal on AFE.
 * @see R101[7] VDLoss
 * @see R101[6] HLock
 * @see R101[5] SLock
 * @see R101[3] VLock
 * @return 0:found Locked signal. 1:VDLoss. other:Failed.
 */
static int raa279972_wait_signal_afe(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;

	if(state->is_dummy || state->input != RAA279972_PORT_AFE)
		return 0;

	WriteTW88(client, 0xFF,0x01);
	for(i=0; i < 100; i++) {
		ReadTW88(client, 0x01, (u8 *)&tmp);
		if(tmp & 0x80) {
			bk_pr_warning("%s VDLoss!\n",__func__);
			return 1;
		}
		tmp &= 0x68;	/* 0110-1000 */
		 if(tmp ==0x68) {
			/* success */
			bk_pr_debug("%s Signal at %d0ms!\n",__func__,i);
			return 0; 
		}
		usleep_range(9000,11000); /* 10ms */
	}
	bk_pr_warning("%s NoSignal!\n",__func__);
	return i;
}

/**
 * wait stable CVBS signal
 * @see R101 see raa279972_wait_signal_afe()
 * @see R101[4] FIELD 0:Even 1:Odd
 * @see R11C[7] 1:Detection in progress
 * @see R130[7:5] SID,PID,FSC
 */
static int raa279972_wait_stable_std(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 r11c,r101,r130;
	int i;
	int count;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF,0x01);
	count=0;
	for(i=0; i < 100; i++) {
		ReadTW88(client, 0x1C, (u8 *)&r11c);
		if((r11c & 0x80) == 0) {
			ReadTW88(client, 0x01, (u8 *)&r101);
			ReadTW88(client, 0x30, (u8 *)&r130);
			if((r101 & 0x40)
			&& (r130 & 0xE0)==0) {
				if(i==0) {
					state->afe_field=1;
					return 0;
				}
				bk_pr_debug("%s i:%d count:%d\n",__func__,i,count);
				if(count >= 3) {
					state->afe_field=0;
					return 0;
				}
				count++;
			}
		}
		usleep_range(9000,11000); /* 10ms */
	}
	bk_pr_warning("%s Failed!\n",__func__);
	state->afe_field=1; /* default */
	return i;
}

/**
 * wait field to generate TOP/BOTTOM field order.
 * removed, because raa279972 provide the top/bottom field order.
 * @see R101[7] VDLoss
 * @see R101[4] FIELD 0:Even 1:Odd
 */
#if 0 //removed.
static void raa279972_afe_wait_field(struct raa279972_state *state, int f)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;

	if(state->is_dummy)
		return;

	WriteTW88(client, 0xFF, 1);
	if(f) {
		while(1) {
			ReadTW88(client, RAA279972_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279972_AFE_STATUS_VDLOSS)
				return;
			if((tmp & RAA279972_AFE_STATUS_FIELD) ==0)
				break;
		}
		while(1) {
			ReadTW88(client, RAA279972_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279972_AFE_STATUS_VDLOSS)
				return;
			if(tmp & RAA279972_AFE_STATUS_FIELD) {
				//usleep_range(4100,4200); /* 4.166ms */
				break;
			}
		}
	}
	else {
		while(1) {
			ReadTW88(client, RAA279972_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279972_AFE_STATUS_VDLOSS)
				return;
			if(tmp & RAA279972_AFE_STATUS_FIELD)
				break;
		}
		while(1) {
			ReadTW88(client, RAA279972_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279972_AFE_STATUS_VDLOSS)
				return;
			if((tmp & RAA279972_AFE_STATUS_FIELD) ==0) {
				//usleep_range(4100,4200); /* 4.166ms */
				break;
			}
		}
	}
}

static void raa279972_afe_print_field(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return;

	WriteTW88(client, 0xFF, 1);
	ReadTW88(client, RAA279972_AFE_STATUS_REG, &tmp);
	bk_pr_debug("%s Field:%d:%d\n",__func__, state->afe_field, tmp & 0x10 ? 1:0);
}
#endif

/**
 * ----------Page2---------------------------------------------------
 */
 
 #if 0 //no one use
/**
 * read FSC value to see the current is 720P59.94Hz or not.
 *
 * @see R266[7] 1:Manual
 * @see R266[6:0]R227[]R268[]R269 FSC value
 * @return 1:59.54Hz if 0xA90907E4
 */
static int raa279972_is_720p59_94_fsc(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x02);
	ReadTW88(client, 0x66, &tmp);
	if(tmp != 0xA9)
		return 0;
	ReadTW88(client, 0x67, &tmp);
	if(tmp != 0x09)
		return 0;
	ReadTW88(client, 0x68, &tmp);
	if(tmp != 0x07)
		return 0;
	ReadTW88(client, 0x69, &tmp);
	if(tmp != 0xE4)
		return 0;

	return 1;
}
#endif

/**
 * check AHD signal
 * @see R280[3] S_NoVideo
 * @see R280[2] S_NoVSync
 * @see R280[1] S_HLock
 * @see R280[0] S_VLock 
 * @return 0:success 1:fail
 */
static bool raa279972_ahd_has_signal(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	if(state->input != RAA279972_PORT_AHD) {
		bk_pr_invalid_input(state, __func__); 
		return 1;
	}

	WriteTW88(client, 0xFF,0x02);
	ReadTW88(client, 0x80, &tmp);
	tmp &= 0x0F;
	if(tmp ==0x03) return 0;
	return 1;
}

/**
 * Read current Video Lock Status
 *
 * R280[1] S_HLock
 * R280[0] S_VLock
 * R290[3] C-Lock status
 */
static int raa279972_check_video_lock_status(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;
	u8 bTemp;

	if(state->is_dummy)
		return 0;

	ReadTW88(client, 0xff, &page);
	WriteTW88(client, 0xff, 2);
	ReadTW88(client, 0x80, &bTemp);
	if((bTemp & 0x0F) != 0x03) {
		bk_pr_err("9972 Err HLock, VLock, R280=%x\n",bTemp);
		WriteTW88(client, 0xff, page);
		return 1;
	}
	ReadTW88(client, 0x90, &bTemp);
	if((bTemp & 0x08) != 0x08) {
		bk_pr_err("9972 Err COLOR, R290=%x\n",bTemp);
		WriteTW88(client, 0xff, page);
		return 1;
	}
	WriteTW88(client, 0xff, page);
	return 0;
}


/**
 * Wait Video Lock Status 
 *
 * count=250 for 500ms
 *
 * R280[1] S_HLock
 * R280[0] S_VLock
 * R290[3] C-Lock status
 */
static int raa279972_wait_video_lock_status(struct raa279972_state *state, int count)
{
	struct i2c_client *client = state->client;
	int i;
	u8 page;
	volatile u8 r80, r90;

	if(state->is_dummy)
		return 0;
	
	ReadTW88(client, 0xFF, &page);

	/* wait VLock */
	WriteTW88(client, 0xFF,0x02);
	for(i=0; i < count /* 250 */; i++) {
		ReadTW88(client, 0x80, &r80);
		if((r80 & 0x03) == 0x03) {
			ReadTW88(client, 0x90, &r90); 
			if(r90 & 0x08)
				break;
		}
		/* max 500mS */
		usleep_range(2000, 2100);
	}
	if(i == count) {
		bk_pr_err("%s Video Lock wait failed...r80:%x r90:%x\n",__func__,r80, r90);
		WriteTW88(client, 0xFF, page);
		return 1;
	}
	WriteTW88(client, 0xFF, page);

	/* 27*2mS on Warm. 157*2mS on Cold */
	bk_pr_debug("%s i:%d *2mS\n",__func__, i);

	return 0;
}


/**
 * wait AHD signal
 * @see R280[3] S_NoVideo
 * @see R280[2] S_NoVSync
 * @see R280[1] S_HLock
 * @see R280[0] S_VLock 
 * @return 0:success
 */
#if 0
static int raa279972_wait_signal_ahd(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;

	if(state->is_dummy)
		return 0;

	if(state->input != RAA279972_PORT_AHD)
		return 0;

	WriteTW88(client, 0xFF,0x02);
	for(i=0; i < 100; i++) {
		ReadTW88(client, 0x80, (u8 *)&tmp);
		tmp &= 0x0F;
		 if(tmp ==0x03) {
			/* success */
			bk_pr_debug("%s Signal at %d0ms!\n",__func__,i);
			return 0; 
		}
		usleep_range(10000,11000); /* 10ms */
	}
	bk_pr_warning("%s NoSignal!\n",__func__);
	return i;
}
#endif

/**
 * read I2C_ID_9972 input video format.
 *
 *
 * R280[3] S_NoVideo
 * R280[2] S_NoVSync
 * R280[1] S_HLock
 * R280[0] S_VLock 
 * R285[]R286[] hTotal
 * R28E[]R28F[] vTotal
 * ex:  
 *  9972 total:1649x750 8bit BUS
 *  9972 total:1650x750 8bit BUS
 */
static int raa279972_ahd_read_video_size(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u16 hTotal, vTotal;
	u8 page;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;
	
	ret = raa279972_wait_video_lock_status(state, 250);
	if(ret) {
		bk_pr_debug("%s NoVideo\n", __func__);
		return ret;
	}
	ReadTW88(client, 0xff, &page);
	WriteTW88(client, 0xff, 2);

	ReadTW88W(client, 0x85, &hTotal);
	ReadTW88W(client, 0x8E, &vTotal);
	
	if(is_double_clk(state))
		bk_pr_debug("9972 total:%dx%d  on 8bit BUS\n", 
			(hTotal / 2) + (hTotal % 2), vTotal);
	else
		bk_pr_debug("9972 total:%dx%d\n", hTotal, vTotal);
	WriteTW88(client, 0xff, page);
	return 0;
}

/**
 * read AHL mode & return AHD_VIDEO_ID_.
 * RAA279972 support only HD.
 * use state->fi for 720P30_37M and 720P59.94 on 720P60.
 * @see R220[2]		SD(NTSC or PAL). If SD, ignore R220[1:0].
 * @see R220[1:0]	HD 00:720P30 01:720P60 10:1080P30 11:xx when R220[2]=0.
 * @see R280[7]		0:I 1:P Non-Interlace on SD. 
 * @see R280[6]		0:50Hz 1:60Hz on SD. (576P50 or 480P60)
 * @see R290[2:0]	0:NTSC(480I) 2:PAL(576I) on SD.
 * @return AHD_VIDEO_ID_xxx or AHD_VIDEO_ID_640X480P60 if failed.
 */
static int raa279972_read_ahd_video_index(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 tmp;
	int index;
	u32 numerator, denominator;

	if(state->is_dummy)
		return state->vid_format;

	index = AHD_VIDEO_ID_640X480P60;
	WriteTW88(client, 0xFF, 0x02);
	ReadTW88(client, RAA279972_AHL_MODE_REG, &tmp);
	if(tmp & 0x04) {
		/* something wrong */
		index = AHD_VIDEO_ID_640X480P60;
		return index;
	}

	/* HD mode */
	tmp &= 0x07;
	switch(tmp) {
	case 0:
		index = AHD_VIDEO_ID_1280X720P30_74M;
		break;
	case 1:
		index = AHD_VIDEO_ID_1280X720P60;
		raa279972_convert_interval_100(&state->fi,
			&numerator, &denominator);
		if(denominator == 30*100)
			index = AHD_VIDEO_ID_1280X720P30_37M;
		else if(denominator == 5994)
			index = AHD_VIDEO_ID_1280X720P59_94;
		break;
	case 2:
		index = AHD_VIDEO_ID_1920X1080P30;
		break;
	default: /* something wrong */
		index = AHD_VIDEO_ID_640X480P60;
		break;
	}
	return index;
}

/**
 * AHD calibration
 *
 * R143[0]  1:Enable DETSTUS for decoder video loss
 * R299[0]  0: clear CAL, 1:set CAL
 * R299[2]  0:comp_off 1:comp_on 
 */
static void raa279972_ahd_calibration(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 bTemp;
	int ret;
	u8 page;

	if(state->is_dummy)
		return;

	ret = raa279972_wait_video_lock_status(state, 250);
	if(ret) {
		DumpRegisters(state);
		return; 
	}

	ReadTW88(client, 0xFF, &page);

	/* start calibration */
	bk_pr_debug("%s Start\n",__func__);
	WriteTW88(client, 0xFF, 0x01);
	ReadTW88(client, 0x43, &bTemp);
	WriteTW88(client, 0x43, bTemp & ~0x01); /* clear DSTS */
		
	WriteTW88(client, 0xFF, 0x02);
	ReadTW88(client, 0x99, &bTemp);
	WriteTW88(client, 0x99, bTemp | 0x01);  /* set CAL */
	msleep(100);	/* Use 2frames, need 3frames */
	WriteTW88(client, 0x99, bTemp & ~0x01); /* clear CAL */

#if 0
	WriteTW88(client, 0xFF, 0x01);
	ReadTW88(client, 0x43, &bTemp);
	WriteTW88(client, 0x43, bTemp | 0x01);  /* set DSTS */
#endif

	WriteTW88(client, 0xFF, 0x02);
	ReadTW88(client, 0x99, &bTemp);
	WriteTW88(client, 0x99, bTemp & ~0x04); /* comp OFF */
	WriteTW88(client, 0x99, bTemp | 0x04);  /* comp ON */

	WriteTW88(client, 0xFF, page);

	return;
}

#define RAA279972_IA_HUE			0xC0	/* R2C0 */
#define RAA279972_IA_CONTRAST_Y		0xC1	/* R2C1 */ //BKTODO: AHD Camera
#define RAA279972_IA_CONTRAST_CB	0xC2	/* R2C2 */
#define RAA279972_IA_CONTRAST_CR	0xC3	/* R2C3 */
#define RAA279972_IA_BRIGHTNESS_Y   0xC4	/* R2C4 */
#define RAA279972_IA_SHARPNESS		0xC5	/* R2C5 */	//BKTODO: AHD Camera

/**
 * IE HUE
 * R2C0
 */
static int raa279972_ie_write_HUE(struct raa279972_state *state, u8 value)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	tmp = value;
	/*convert SW to HW*/
	if(tmp==32)	   tmp = 32;     /*32	 =>32	 */
	else if(tmp < 32) tmp += 33; /*0..31 =>33..63*/
	else			  tmp -= 33; /*33..63=>0..31 */
	WriteTW88(client, 0xFF, 0x02);
	WriteTW88(client, (u8)RAA279972_IA_HUE, tmp);

	return 0; 
}

/**
 * IE CONTRAST
 * R2C1
 */
static int raa279972_ie_write_CONTRAST(struct raa279972_state *state, u8 value)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x02);
	WriteTW88(client, (u8)RAA279972_IA_CONTRAST_Y, value);

	return 0; 
}

/**
 * IE SATURATION
 * R2C2 & R2C3
 */
static int raa279972_ie_write_SATURATION(struct raa279972_state *state, u8 value)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x02);
	WriteTW88(client, (u8)RAA279972_IA_CONTRAST_CB, value);
	WriteTW88(client, (u8)RAA279972_IA_CONTRAST_CR, value);

	return 0; 
}

/**
 * IE BRIGHTNESS
 * R2C4
 */
static int raa279972_ie_write_BRIGHTNESS(struct raa279972_state *state, u8 value)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x02);
	WriteTW88(client, (u8)RAA279972_IA_BRIGHTNESS_Y, value);
	
	return 0;
}

/**
 * IE SHARPNESS
 * R2C5
 */
static int raa279972_ie_write_SHARPNESS(struct raa279972_state *state, u8 value)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x02);
	ReadTW88(client, RAA279972_IA_SHARPNESS, &tmp);
	tmp &= 0xF0;
	WriteTW88(client, RAA279972_IA_SHARPNESS, tmp | value);

	return 0; 
}

/**
 * ----------Page3----------for MIPITX-------------------------------
 */

/**
 * control MIPITX Power
 * @see R370[7] PD_mipi 0:PowerUp, 1:PowerDown
 *
 * example
 *  raa279972_mipitx_power(state, 1);
 *  read pic_height
 *  raa279972_mipitx_power(state, 0);
 */
static int raa279972_mipitx_power(struct raa279972_state *state, bool flag_on)
{
	struct i2c_client *client = state->client;
	u8 val;
	u8 page;

	bk_pr_debug("%s on:%d\n",__func__, flag_on);

	if(state->is_dummy)
		return 0;

	ReadTW88(client, 0xFF, &page);

	WriteTW88(client, 0xff, 3);
	ReadTW88(client, 0x70, (u8 *)&val);
	if(flag_on)	val &= ~0x80;
	else		val |=  0x80;
	WriteTW88(client, 0x70, val);

	WriteTW88(client, 0xFF, page);
	return 0;
}

/**
 * control hvctr_sync for CVBS
 * @see R379[5] 1:Use H/V counter to calculate FS/FE/Line packet location.
 */
static void raa279972_hvctr_sync(struct raa279972_state *state, int enable)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return;

	WriteTW88(client,0xFF,3);
	ReadTW88(client, 0x79, &bTemp);
	if(enable)	bTemp |= 0x20;
	else		bTemp &= ~0x20;
	WriteTW88(client,0x79,bTemp);
	WriteTW88(client,0xFF,0);
}

#if 0
/**
 * check 16bit(UYVY) or 24bit(BGR)
 * removed because driver supports only 16bit YUV.
 * @see R379[7:6] 01b:16bit 10b:24bit
 */
static int raa279972_mipi_is_rgb(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x03);
	ReadTW88(client, 0x79, &tmp);
	return (tmp & 0x80);
}
#endif

/**
 * set Virtial Channel
 * If it is not 0, you shoud enable &vin1,&vin2, or &vin3 on DeviceTree.
 *
 * register
 *   R37F[1:0]  0:VC0 1:VC1 2:VC2 3:VC3 
 */
static int raa279972_set_virtual_channel(struct raa279972_state *state, int _vc)
{
	struct i2c_client *client = state->client;
	u8 val, page;
	int vc;

	if(state->is_dummy)
		return 0;

	bk_pr_debug("%s vc:0x%x\n",__func__, _vc);

	switch(_vc) {
	case 0x01: vc = 0; break;
	case 0x02: vc = 1; break;
	case 0x04: vc = 2; break;
	case 0x08: vc = 3; break;
	default:
		bk_pr_debug("%s vc need 0x01,0x02,0x04,0x08!\n",__func__, _vc);
		return 0;
	}


	ReadTW88(client, 0xFF, &page);
	
	WriteTW88(client, 0xFF, 3);
	ReadTW88(client, 0x7F, &val);
	val &= 0xFC;
	val |= vc;
	WriteTW88(client, 0x7F, val);

	WriteTW88(client, 0xFF, page);
	return 0;
}

/**
 * wait MIPI_ON state
 * @see R394[7] mipi_on_sync
 *
 * if MIPI_ON, we can read PIC_HEIGHT R394[2:0]R395[7:0]
 */
static int raa279972_mipitx_wait_mipi_on(struct raa279972_state *state, int wait)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;
	u8 page;

	if(state->is_dummy)
		return 0;

	ReadTW88(client, 0xff, &page);
	WriteTW88(client,0xFF,3);
	for(i=0; i < wait; i++) {
		ReadTW88(client,0x94, (u8 *)&tmp);
		if(tmp & 0x80)
			break;
		usleep_range(1000,1100);
	}
	if(i==wait)
		bk_pr_err("%s %dms FAILED\n",__func__,i);
	else
		bk_pr_debug("%s %dms\n",__func__,i);
	WriteTW88(client,0xFF,0);
	WriteTW88(client, 0xff, page);
	
	return 0;
}

/**
 * Read Current pic_height value 
 *
 * R394[2:0]R395[7:0] pic_height
 */
static int raa279972_mipitx_pic_height(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u16 height;
	u8 page;

	if(state->is_dummy)
		return 0;
	
	ReadTW88(client, 0xFF, &page);
	WriteTW88(client,0xFF,3);
	ReadTW88W(client, 0x94, &height);
	height &= 0x07FF;

	WriteTW88(client,0xFF,page);
	return height;
}

/**
 * wait MIPI_ON state
 * @see R394[7] mipi_on_sync.
 * Use PIC_HEIGHT R394[2:0]R395[7:0] that has 0x7FF on the failed MIPI_ON state.
 *
 * See R389[] WAIT_FRAME.  (R69C[] on 9974)
 */
static int raa279972_mipitx_wait_pic_height(struct raa279972_state *state, int wait)
{
	struct i2c_client *client = state->client;
	volatile u16 height;
	u16 pic_height_min, pic_height_max;
	int i;
	u8 page;
	int ret = 0;

	if(state->is_dummy)
		return 0;

	pic_height_min = pic_height_max = picture_height(state);
	pic_height_min--;
	pic_height_max++;

	ReadTW88(client, 0xff, &page);
	WriteTW88(client,0xFF,3);
	for(i=0; i < wait; i++) {
		ReadTW88W(client, 0x94, &height);
		height &= 0x07FF;
		if(height != 0x7FF) {
			//bk_pr_debug("%s %dms height:%d\n",__func__,i,height);
			if(height > pic_height_min
			&& height < pic_height_max)
				break;
		}
		usleep_range(1000,1100); 
	}
	WriteTW88(client, 0xff, page);

	if(i==wait) {
		bk_pr_err("%s %dms FAILED\n",__func__,i);
		ret = 1;
	}
	else { 
		bk_pr_debugxx("%s PIC_HEIGHT=%d loop:%d\n", __func__, height, i);
	}

	return ret;
}
 
/**
 * read I2C_ID_9972 MIPI_TX PIC_HEIGHT.
 *
 *  ex:
 *	  debug_read_9972_mipi_tx [0] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [1] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [2] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [3] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [4] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [5] PIC_HEIGHT=1080
 *
 * R370
 * R394[7]
 * R394[6:0]R395[] pic_height
 */
static int raa279972_mipitx_read_video_size(struct raa279972_state *state)
{
	int pic_height;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;

	if(state->streaming == true)
		return 0;

	raa279972_mipitx_power(state, 1);

	/* wait---max 200ms */
	ret = raa279972_mipitx_wait_mipi_on(state, 200);
	if(ret) {
		bk_pr_err("%s Err wait MIPI_ON\n",__func__);
		raa279972_mipitx_power(state, 0);
		return -1;
	}

	/* wait---max 200ms */
	ret = raa279972_mipitx_wait_pic_height(state, 200);
	if(ret) {
		bk_pr_err("%s Err wait PIC_HEIGHT\n",__func__);
		raa279972_mipitx_power(state, 0);
		return -1;
	}

	pic_height = raa279972_mipitx_pic_height(state);
	bk_pr_debug("9972 PIC_HEIGHT=%d\n", pic_height);

	raa279972_mipitx_power(state, 0);

	return 0;
}

/**
 * TestPatterm
 * @see state
 * @see value 0:OFF 1:ON
 *
 * R39D[7]
 *
 */
static int raa279972_mipitx_write_TEST_PATTERN(struct raa279972_state *state, u8 value)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0xFF, 0x03);
	ReadTW88(client, 0x9D, &tmp);
	tmp &= 0x7F;
	if(value) tmp |= 0x80;
	WriteTW88(client, 0x9D, tmp);

	return 0; 
}

/**
 * ----------Page4---------------------------------------------------
 */

//===============================================================
//
//===============================================================

/**
 *		  I2C_ID(ALIAS_ID for WriteCC)
 * 9972	 0x36(0x7A on 8 bit)
 * 9971	 0x16
 * 9135	 0x30
 * OX01F	0x36
 * TC358748 0x0E
 * 
 *
 * root@v3x:~# i2cdetect -r 0
 *	  0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f
 * 00:        -- -- -- -- -- -- -- -- -- -- -- -- -- 
 * 10: -- -- -- -- -- -- 16 -- -- -- -- -- -- 1d 1e -- 
 * 20: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
 * 30: 30 -- -- -- -- -- 36 -- UU UU -- -- UU UU -- UU 
 * 40: -- -- -- -- 44 -- -- -- -- -- -- -- -- -- -- -- 
 * 50: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
 * 60: -- -- -- -- -- -- -- -- -- -- 6a -- -- -- -- -- 
 * 70: 70 -- -- -- -- -- -- --		
 */
//-------------------------------------------------------------------
// ControlChannel(CCH)
//-------------------------------------------------------------------

/**
 * Set RemoteCC ID
 *
 * @param state
 * @param idx		   table index
 * @param remote_id	 if remote_id[7]==1, 16bit index mode.
 * @param alias_id
 *
 *  R400[]	  Remote AHL TX ID.
 *  R401[]	  Alias ID that is used by Host to access the remote AHL Tx
 *
 *  R402[7]	 16bit idx 
 *  R402[6:0]   Slave ID that is used by Remote ALH TX.
 *  R403[]	  Alias ID that is used by Host
 *
 *  R404[7]	 16bit idx
 *  R404[6:0]   Slave ID that is used by Remote ALH TX.
 *  R405[]	  Alias ID that is used by Host
 */
/*
BKNote: idx 0   for 9971. 8bit only
		idx 1   if 16bit, add (0x80) on remote_id.
		idx 2   if 16bit, add (0x80) on remote_id.
*/
static int Set_RemoteCC_ID(struct raa279972_state *state,
	int idx, u8 remote_id, u8 alias_id)
{
	struct i2c_client *client = state->client;
	u8 page;

	if(state->is_dummy)
		return 0;

	if(idx > 2)
		return -1;

	ReadTW88(client, 0xff, &page);

	WriteTW88(client, 0xff, 4);
	WriteTW88(client, 0x00+idx*2, remote_id);
	WriteTW88(client, 0x01+idx*2, alias_id);

	WriteTW88(client, 0xff, page);
	return 0;
}

/**
 * check status after WriteCC()
 *
 *
 * R011[0]	  IRQ2_0 Set when I2C remote write fail.
 *
 * R417[3]	  ClrI2cwDrop
 *			  Write 1 to this bit clear the drop counter for CCH I2c write.
 *
 * R418[1]	  DisVideoBlocking
 *			  0: CCH can only send traffic when the internal blocking signal is low.
 *			  1: Allows the CCH to issue traffic when video is active
 * R430[3:0]	WrStatus
 *			  [7] I2CW_ERROR
 *			  [3] Busy 0:Idle, 1:Busy
 *			  [2] CRC
 *			  [1] Timeout. No ACK packet within Ack Window
 *			  [0] Done. CRC and Timeout are valid only when Done==1.
 */
static int raa279972_cch_check_WrStatus(struct raa279972_state *state, u16 remote_alias_id)
{
	struct i2c_client *client = state->client;
	u8 page, bTemp, irq72;
	volatile u8 status;
	int ret = 0;

	if(state->is_dummy)
		return 0;

	ReadTW88(client, 0xff, &page);
	WriteTW88(client, 0xff, 0x04);

	/* check vblank on, wait 17ms(16.67mS on 60Hz). */
	/* For 30Hz, wait 34mS(33.34ms on 30Hz) */
	ReadTW88(client, 0x18, &bTemp);
	if ((bTemp & 2) == 0)	   
		usleep_range(34000, 35000);

	/* for checking overflow, other can be checked by irq */
	ReadTW88(client, 0x30, &status);

	WriteTW88(client, 0xFF, 0x00);
	ReadTW88(client, 0x11, &bTemp);
	irq72 = bTemp & 0x01;
	if (irq72) {
		/* clear error for retry */
		WriteTW88(client, 0x11, irq72); 
		bk_pr_debug("WriteCC IRQ Err. (%02x) Status:0x%x", 
			remote_alias_id << 1, status);
		ret = -1;
	}
	else if (status & 0x80) {   /* FIFO overflow error */
		bk_pr_debug("WriteCC FIFO Err. (%02x) Status:0x%x\n",
			remote_alias_id << 1, status);
		WriteTW88(client, 0xff, 0x04);
		ReadTW88(client, 0x17, &bTemp);
		/* clear FIFO overflow error */
		WriteTW88(client, 0x17, bTemp | 0x08);
		ret = -1;
	}
	else {
		/* just double-confirm */
		if((status & 0x01) == 0x00)
			bk_pr_debug("%s Warn Done bit\n", __func__);
		else {
			if(status & 0x02)
				bk_pr_debug("%s Warn Timeout bit\n", __func__);
			if(status & 0x04)
				bk_pr_debug("%s Warn CRC bit\n", __func__);
			if(status & 0x08)
				bk_pr_debug("%s Warn Busy bit\n", __func__);
		}
	}
	WriteTW88(client, 0xff, page);
	return ret;
}

/**
 * start ControlChannel(CCH) with mail.
 *
 * R40C[7:1] GpioType
 *		   [7] 0: GPO mode, if 1:GPI mode
 *		   [5] 0: GPO Register
 *		   [4] 0: Level
 *		   [3:2] 00:GPIO0
 *		   [1] 1:logic one
 * R40C[0]   Start GpioCmd
 *
 * R43A[3:0] Status of CCH Send Mail command
 *			  [3] Busy 0:Idle, 1:Busy
 *			  [2] CRC
 *			  [1] Timeout. No ACK packet within Ack Window
 *			  [0] Done. CRC and Timeout are valid only when Done==1.
 */
static int raa279972_cch_start(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 status;
	u8 page;
	int i;

	if(state->is_dummy)
		return 0;

	bk_pr_debug("start ControlChannel(CCH) with mail\n");

	ReadTW88(client, 0xff, &page);

	WriteTW88(client, 0xFF, 0x04);
	for(i=0; i < 100; i++) {
		/* Send GPIO command for I2C-M mode */
		WriteTW88(client, 0x0C, 0x03);
		usleep_range(1000, 1100);
		ReadTW88(client, 0x3A, &status);
		if(status == 0x01)
			break;
	}
	if(i==100) {
		bk_pr_err("%s Failed\n", __func__);
		WriteTW88(client, 0xFF, page);
		return -1;
	}
	if(i)
		bk_pr_debug("%s Warn GPIO retry:%d\n", __func__, i);

	WriteTW88(client, 0xFF, page);
	return 0;
}

/**
 * Initialze ControlChannel(CCH)
 * update state->cch.
 *
 * R0F8[]   CCH clock   0x22:121.5MHz, 0x1E:108MHz
 * R417[]   Clear CCH counters.
 * R418[1]  DisVideoBlocking. 
 *		  1: Allows the CCH to issue traffic even when video is active
 * R41A[]   VBDELAYLO
 * R43A[3:0] Status of CCH Send Mail command
 *			  [3] Busy 0:Idle, 1:Busy
 *			  [2] CRC
 *			  [1] Timeout. No ACK packet within Ack Window
 *			  [0] Done. CRC and Timeout are valid only when Done==1.
 * R470[]   TRXCONF0
 * R472[]   TRXCONF2	0x07	[7:5]=000b FD Current. 0.625uA(default)
 *								[4:2]=001b Phase Detector current. 3.75uA.
 *								[1:0]=11b  Loop Filter. 1.5K.
 * R473[]   TRXCONF3	0xFE	[7:4]=1111b TX drive strength.
 *								[3]		 Reserved. RO.
 *								[2:0]=110b  Reserved for future use ???
 */
static int raa279972_cch_init(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 page; //, status;
	u8 data[6];
	int ret;

	if(state->is_dummy)
		return 0;

	if(state->vid_source == 2)
		//AHD does not support CCH
		return 0;

	bk_pr_debug("Initialize ControlChannel Registers\n");

	ReadTW88(client, 0xff, &page);

	/* set slave addresses, main:71, slave1:HDMI, slave2:MIPI */
	Set_RemoteCC_ID(state, 0, I2C_ID_9971, ALIAS_ID_9971); 
	Set_RemoteCC_ID(state, 1, I2C_ID_SIL9135, ALIAS_ID_SIL9135);			/* 8bit */
	Set_RemoteCC_ID(state, 2, I2C_ID_TC358748 | 0x80, ALIAS_ID_TC358748);	/* 16bit */
	if(state->vid_source == 0)	  /* ISP mode & 720P30*/
		Set_RemoteCC_ID(state, 2, I2C_ID_OX01F | 0x80, ALIAS_ID_OX01F);		/* 16bit */

#if 1 //debugging
	WriteTW88(client, 0xFF, 4);
	ReadTW88(client, 0x00, &data[0]);
	ReadTW88(client, 0x01, &data[1]);
	ReadTW88(client, 0x02, &data[2]);
	ReadTW88(client, 0x03, &data[3]);
	ReadTW88(client, 0x04, &data[4]);
	ReadTW88(client, 0x05, &data[5]);
	bk_pr_debug("cch %02x|%02x %02x|%02x %02x|%02x\n",
		data[0],data[1],data[2],data[3],data[4],data[5]);
#endif

	state->cch = 1;
	ret = raa279972_cch_start(state);
	if (ret) {
		bk_pr_err("%s cch_start Failed\n", __func__);
		WriteTW88(client, 0xFF, page);
		state->cch = 0; /* Failed. If you want, enable TestPattern */
#ifdef USE_TESTPATTERN_IF_FAILED
		bk_pr_err("%s Enable TestPattern\n", __func__);
		raa279972_mipitx_write_TEST_PATTERN(state, 1);
#else
		return -1;
#endif
	}

	WriteTW88(client, 0xFF, page);
	return 0;
}

/**
 * ----------For 9971 client ----------------------------------------
 */
 
/**
 * Read 9971 ID.
 * update state->ch=0 if failed.
 *
 *  R000[]  ID
 *  R001[]  Rev
 */ 
static int raa279972_9971_read_id(struct raa279972_state *state, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	/* read AHL_TX */
	ret = _ReadCC(state, I2C_ID_9971, 0x00,1, data,2);
	if((ret==0) && (data[0]==RAA279971_CHIP_ID)) {
		if(info_msg)
			pr_info("Connect 9971 (%02x|%02x) ID:%02X REV:%02X", 
				I2C_ID_9971, ALIAS_ID_9971, data[0], data[1]);
		else
			bk_pr_debug("Connect 9971 (%02x|%02x) ID:%02X REV:%02X", 
				I2C_ID_9971, ALIAS_ID_9971, data[0], data[1]);
	}
	else {
		bk_pr_err("Link 9971 (%02x|%02x) Failed!\n", I2C_ID_9971, ALIAS_ID_9971);

		state->cch = 0; /* disable */
		return -1;
	}
	return 0;
}

/**
 * wait 9971 with VDLoss  
 *
 * 9971 R016[0] VDLoss
 */
static int raa279972_9971_wait_signal(struct raa279972_state *state)
{
	int i;
	volatile u8 status;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch ==0)
		return 0;

	WriteCC(state, ALIAS_ID_9971, 0xff, 0x00);
	for(i = 0; i < 100; i++) {
		ReadCC(state, I2C_ID_9971, 0x16, &status);
		if ((status & 0x01)==0) {
			bk_pr_debug("%s i:%d OK\n", __func__, i);
			return 0;
		}
		/* wait max 1Sec */
		usleep_range(1000*10, 1100*10);
	}
	bk_pr_err("%s VDLOSS (%02X|%02X) R016 = 0x%02x\n",
		__func__, I2C_ID_9971, ALIAS_ID_9971, status);

	return 1;
}

/**
 * Reset mipi_rx on 9971
 *
 * 9971 R063[0] MIPIRX soft reset
 */
static int raa279972_9971_reset_mipirx(struct raa279972_state *state, int cnt)
{
	u8 bTemp;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch ==0)
		return 0;

	WriteCC(state, ALIAS_ID_9971, 0xff, 0x00);
	ReadCC(state, I2C_ID_9971, 0x63, &bTemp); 
	/* MIPI RX RESETB */
	WriteCC(state, ALIAS_ID_9971, 0x63, bTemp & ~0x01); /* 0x62 */
	WriteCC(state, ALIAS_ID_9971, 0x63, bTemp |  0x01); /* 0x63 */

	return 0;
}

/**
 * wait 9971 mipirx state
 * R08C[]R08D[] pic_height
 */
static int raa279972_9971_mipirx_wait(struct raa279972_state *state, int cnt)
{
	u16 height;
	int i;
	u16 target_height;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch ==0)
		return 0;

	if(state->vid_format == 2)
		target_height = 1080 - 4;
	else		
		target_height = 720 - 2;

	WriteCC(state, ALIAS_ID_9971, 0xff, 0x00);
	for(i=0; i < cnt; i++) {
		ReadCCW(state, I2C_ID_9971, 0x8C, &height);
		
		if(height > target_height)
			break;

		//--bk_pr_debug("%s i:%d height:%d\n",__func__, i, height);

		usleep_range(1000, 1100); /* 1ms * 200 */

	}
	if(i == cnt) {
		bk_pr_err("%s Err height:%d\n",__func__, height);
		return -1;
	}
	//12  12  13 14
	bk_pr_debug("%s %dms height:%d\n",__func__, i, height);
	return 0;
}

/**
 * read I2C_ID_9971 input video format.
 * use state->hdmi_mode.
 *
 * ex:  9971 1920x1080@30 74MHz total:2200x1125 8bit BUS
 *	  9971 1280x720@30 37MHz total:1650x750 8bit BUS
 */
static int raa279972_9971_read_video_size(struct raa279972_state *state)
{
	u8 bTemp;
	u16 hActive, vActive;
	u16 hTotal, vTotal;
	u32 dclk, vFreq, v27 = 1;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	ReadCC(state, I2C_ID_9971, 0x16, &bTemp);
	if(bTemp & 0x01) {
		bk_pr_err("%s Err VDLOSS\n",__func__);
		return 1;
	}
	ReadCCDW(state, I2C_ID_9971, 0xA8, &v27);
	ReadCCW(state, I2C_ID_9971, 0xA0, &hTotal);
	ReadCCW(state, I2C_ID_9971, 0xA6, &vTotal);

	dclk = hTotal * vTotal * 27 / v27;
	vFreq = 27000000 / v27;
	
	ReadCCW(state, I2C_ID_9971, 0xA4, &hActive);
	ReadCCW(state, I2C_ID_9971, 0xAC, &vActive);

	if(is_double_clk(state)) {
		bk_pr_debugxx("9971 %dx%d@%d %dMHz total:%dx%d on 8bit BUS\n", 
			hActive/2, vActive, vFreq, dclk/2, hTotal/2, vTotal);
	}
	else {
		bk_pr_debugxx("9971 %dx%d@%d %dMHz total:%dx%d\n", 
			hActive, vActive, vFreq, dclk, hTotal, vTotal);
	}

	return 0;
}

/**
 * ----------For OX01F client----------------------------------------
 */
static int raa279972_OX01F_read_id(struct raa279972_state *state, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	if(state->vid_source == 1) {
		bk_pr_err("%s Err OX01F support on ISP mode only\n",__func__);
		return -1;
	}

	/* ISP mode */
	ret = _ReadCC(state, I2C_ID_OX01F, 0x0000,2, data,2);
	if(ret == 0) {
		if(info_msg)
			bk_pr_err("Connect OX01F (%02x|%02x) SW Version %02X%02X\n", 
				I2C_ID_OX01F, ALIAS_ID_OX01F, data[0],data[1]);
		else
			bk_pr_debug("Connect OX01F (%02x|%02x) SW Version %02X%02X\n", 
				I2C_ID_OX01F, ALIAS_ID_OX01F, data[0],data[1]);
	}
	else
		bk_pr_err("Link OX01F (%02x|%02x) Failed!\n", I2C_ID_OX01F, ALIAS_ID_OX01F);

	return 0;
}

/**
 * ----------For SIL9135 client--------------------------------------
 */
static int raa279972_SIL9135_read_id(struct raa279972_state *state, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	if(state->vid_source != 1) {
		bk_pr_err("%s Err SIL9135 support on HDMI mode only\n",__func__);
		return -1;
	}

	ret = _ReadCC(state, I2C_ID_SIL9135, 0x02,1, data,2);
	if((ret==0) && data[1]==0x91 && data[0]==0x35) {
		if(info_msg)
			bk_pr_err("Connect 9135 (%02x|%02x) ID:%02X%02X\n", 
				I2C_ID_SIL9135, ALIAS_ID_SIL9135, data[1], data[0]);
		else
			bk_pr_debug("Connect 9135 (%02x|%02x) ID:%02X%02X\n", 
				I2C_ID_SIL9135, ALIAS_ID_SIL9135, data[1], data[0]);
		//state->sil9135=1;
	}
	else
		bk_pr_err("Link 9135 (%02x|%02x) Failed!\n", I2C_ID_SIL9135, ALIAS_ID_SIL9135);

	return 0;
}

/**
 * wait SIL9135 INPUT video
 */
static int raa279972_SIL9135_wait(struct raa279972_state *state, int cnt)
{
	u16 target_height;
	u16 vActive;
	int i;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	if(state->vid_source==0)
		return -1;  

	if(state->vid_format == 2)
		target_height = 1080 - 4;
	else
		target_height = 720 - 2;

	for(i=0; i < cnt; i++) {
		vActive = 0;
		ReadCC_12LE(state, I2C_ID_SIL9135, 0x50, &vActive);
		vActive &= 0x1FFF;

		if(vActive > target_height)
			break;

		bk_pr_debug("%s i:%d vActive:%d\n",__func__, i, vActive);
		
		usleep_range(1000, 1100);  

	}
	if(i == cnt) {
		bk_pr_err("%s Err vActive:%d\n",__func__, vActive);
		return -1;
	}

	bk_pr_debug("%s END i:%d vActive:%d\n",__func__, i, vActive);
	return 0; 
}

/**
 * read ALIAS_ID_SIL9135 video format.
 * save state->hdmi_mode.
 *	  state->hdmi_vdclk
 *
 * ex:  SIL9135 Input 1920x1080 74MHz
 *	  -> 8bit_mode vdclk:148MHz
 */
static int raa279972_SIL9135_read_video_size(struct raa279972_state *state)
{
	u8 data[2];
	u16 pix, hActive, vActive;
	u32 pclk;
	u8 input_clk_rep;
	u8 x2_clk;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	if(state->vid_source==0)
		return 0;

	ReadCC(state, I2C_ID_SIL9135, 0x06, &data[0]);
	if((data[0] & 0x13) != 0x13) {
		bk_pr_err("%s Err %s %s %s\n",__func__,
			(data[0] & 0x01) ? "":"DE",
			(data[0] & 0x02) ? "":"CLK",
			(data[0] & 0x10) ? "":"PCLK" );
		return 1;
	}

	ReadCC_12LE(state, I2C_ID_SIL9135, 0x4E, &hActive);
	hActive &= 0x1FFF;

	ReadCC_12LE(state, I2C_ID_SIL9135, 0x50, &vActive);
	vActive &= 0x1FFF;

	pclk=  27*2048;
	ReadCC_12LE(state, I2C_ID_SIL9135, 0x6E, &pix);
	pix &= 0x0FFF;
	pclk /= pix;

	ReadCC(state, I2C_ID_SIL9135, 0x08, &data[0]);
	input_clk_rep = (data[0] & 0x30) >> 4;
	if(input_clk_rep == 2)
		bk_pr_err("Invalid input_clk_rep 2");
	if(input_clk_rep == 3)
		bk_pr_err("Invalid input_clk_rep 3");

	if(input_clk_rep == 1)
		pclk >>= 1;

	ReadCC(state, I2C_ID_SIL9135, 0x81, &data[0]);
	x2_clk = data[0] & 0x02 ? 1:0;

	if((input_clk_rep == 1) && x2_clk)
		bk_pr_debugxx("SIL9135 Input %dx%d %d*2MHz 8bit\n", hActive, vActive, pclk);
	else
		bk_pr_debugxx("SIL9135 Input %dx%d %dMHz\n", hActive, vActive, pclk);

	//assume YUV422 output
	return 0;
}

/**
 * ----------For TC358748 client-------------------------------------
 */
static int raa279972_TC358748_read_id(struct raa279972_state *state, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	if(state->vid_source == 0) {
		bk_pr_err("%s Err TC358748 support in HDMI mode\n",__func__);
		return -1;
	}
	if(state->vid_media != 2) {
		bk_pr_err("%s Err TC358748 support in HDMI+MIPIRX mode\n",__func__);
		return -1;
	}

	ret = _ReadCC(state, I2C_ID_TC358748, (u16)0x0000,2, data,2);
	if(ret)
		ret = _ReadCC(state, I2C_ID_TC358748, (u16)0x0000,2, data,2);

	if(ret==0 && data[0]==0x44 && data[1]==0x01) {
		if(info_msg)
			bk_pr_err("Connect TC (%02x|%02x) ID:%02X%02X\n",
				I2C_ID_TC358748, ALIAS_ID_TC358748, data[0], data[1]);
		else
			bk_pr_debug("Connect TC (%02x|%02x) ID:%02X%02X\n",
				I2C_ID_TC358748, ALIAS_ID_TC358748, data[0], data[1]);
	}
	else
		bk_pr_err("Link TC (%02x|%02x) Failed!\n", I2C_ID_TC358748, ALIAS_ID_TC358748);

	return 0;
}


static int raa279972_TC358748_read_video_size(struct raa279972_state *state)
{
	u16 WordCount;
	u16 pic_height;

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch == 0 || state->debug == 0)
		return 0;

	if(state->vid_source == 0
	|| state->vid_media  != 2)
		return 0;

	ReadCCW(state, I2C_ID_9971, 0x6A, &WordCount);
	ReadCCW(state, I2C_ID_9971, 0x8C, &pic_height);
	bk_pr_debugxx("9971 MIPI_RX WC:%d pic_height:%d\n",WordCount, pic_height);
	
	return 0;
}

/**
 * ----------For TW8842 Panel ---------------------------------------
 */

#ifdef SUPPORT_8842
/**
 * check panel chip id.
 * If failed, set state->panel=0
 */
static int tw8842_read_id(struct raa279972_state *state, int info_msg)
{
	struct i2c_client *client = state->client;
	u8 bTemp;
	int ret;

	if(state->is_dummy || state->panel == 0)
		return 0;

	ret = WriteI2C(client, I2C_ID_8842, 0xFF, 0x00);
	if(ret) {
		bk_pr_err("%s Err WriteI2C (%02X)\n",__func__, I2C_ID_8842);
		state->panel = 0; /* disable */
		bk_pr_err("%s disable Panel\n",__func__);
		return 1;
	}

	ReadI2C(client, I2C_ID_8842, 0x00, &bTemp);
	if(bTemp != RAA278842_CHIP_ID) {
		bk_pr_err("%s Err Invalid Panel Chip Id 0x%x->0x%x\n",
			__func__, RAA278842_CHIP_ID, bTemp);
		state->panel = 0; /* disable */
		bk_pr_err("%s disable Panel\n",__func__);
		return 2;
	}
	ReadI2C(client, I2C_ID_8842, 0x01, &bTemp);
	if(info_msg)
		bk_pr_err("Connect 8842 (%02x) ID:%02X Rev:%02X\n", 
			I2C_ID_8842, RAA278842_CHIP_ID, bTemp);
	else
		bk_pr_debug("Connect 8842 (%02x) ID:%02X Rev:%02X\n", 
			I2C_ID_8842, RAA278842_CHIP_ID, bTemp);
	return 0;
}

/**
 * Init 8842 Panel Controller	
 *
 *  panel = <1080>;	 //0:disable, 720 or 1080
 *  vid.format = <0>;   //0:720P30 1:720P60 2:1080P30 3:720P59
 */
static void tw8842_init(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	int resolution;
	int vfreq;
	int pclk;

	if(state->is_dummy || state->panel == 0)
		return;

	switch(state->vid_format) {
	case AHD_VIDEO_ID_1280X720P30_37M: resolution = 720;  vfreq = 30; pclk=37; break;
	case AHD_VIDEO_ID_1280X720P60:     resolution = 720;  vfreq = 60; pclk=74; break;
	case AHD_VIDEO_ID_1920X1080P30:    resolution = 1080; vfreq = 30; pclk=74; break;
	case AHD_VIDEO_ID_1280X720P59_94:  resolution = 720;  vfreq = 59; pclk=74; break;
	case AHD_VIDEO_ID_1280X720P30_74M: resolution = 720;  vfreq = 30; pclk=74; break;
	default:
		bk_pr_err("%s Err unknown vid_format:%d\n",__func__,state->vid_format);
		return;
	}

	pr_debug("Init RAA278842  panel:%d video:%d@%dHz\n", 
		state->panel, resolution, vfreq);

	WriteI2C_array(client, Reg_RAA278842_Init_default);
	if(resolution == 1080)
		WriteI2C_array(client, Reg_RAA278842_Init_1080Video);

	if(state->panel == 1080) {
		WriteI2C_array(client, Reg_RAA278842_1080Panel_default);
		if(resolution == 1080)
			WriteI2C_array(client, Reg_RAA278842_1080Panel_1080Video);
	}
	else {
		if(resolution == 1080) {
			bk_pr_debug("Put Correct scaler value: 0x202~0x205\n");
			WriteI2C_array(client, Reg_RAA278842_720Panel_1080Video);
		}
	}
	switch(state->vid_format) {
	case AHD_VIDEO_ID_1280X720P30_37M:
		WriteI2C(client, I2C_ID_8842, 0xFF, 0x00);
		WriteI2C(client, I2C_ID_8842, 0xE2, 0x01);
		break;
	case AHD_VIDEO_ID_1280X720P60:
	case AHD_VIDEO_ID_1920X1080P30:
	case AHD_VIDEO_ID_1280X720P59_94:
		//--WriteI2C(client, I2C_ID_8842, 0xFF, 0x00);
		//--WriteI2C(client, I2C_ID_8842, 0xE2, 0x00);
		break;
	case AHD_VIDEO_ID_1280X720P30_74M: 
		/* BKTODO */
		break;
	default:
		break;
	}
}
#endif

//===============================================================
//
//===============================================================

/**
 * update Remote ALH TX
 *
 * TC358748 need the SIL9135 clock on RAA279971_AHL_R12.
 * Download SIL9135 table and then check TC358748 ID.
 */
/**
 *  vid_source  vid_media	   vid_format
 *  ----		----			----
 *  ISP			DVP				720p30
 *				BT656			720P30
 *				MIPIRX			720P30 (TBD)
 *  
 *  HDMI		DVP				X
 *				BT656(8bit)		720p30, 720p60, 1080p30
 *				MIPIRX(16bit)	720p30, 720p60, 1080p30
 *				Note: TC358748 need to initialize SIL9135 first to get Clock.
 *
 *  AHD			???				720P30
 */
static int raa279972_cch_update_remote(struct raa279972_state *state, int info_msg)
{
	int ret;
	u8 bTemp;

	bk_pr_debug("cch_update_remote\n");

	if(state->is_dummy)
		return 0;

	if(state->vid_source==2) {
		/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
		return 0;
	}
	
	ret = raa279972_cch_init(state);
	if(ret) {
		bk_pr_err("%s Err cch_init()!!! Stop here !!!\n",__func__);
		return -1;
	}

	ret = bk_pr_vid_info(state, __func__, 0);
	if(ret)
		return -1;

	/* read 9971 ID */
	ret = raa279972_9971_read_id(state, info_msg);
	if(ret) {
		pr_info(" -->Fail\n");
#ifdef USE_TESTPATTERN_IF_FAILED
		bk_pr_err("%s Enable TestPattern\n", __func__);
		raa279972_mipitx_write_TEST_PATTERN(state, 1);
#endif
		return -1;
	}

	WriteCC_array(state, Reg_RAA279971_Init);

	if(state->vid_source==0) {
		/* ISP input */

		if(state->vid_format != 0) {
			bk_pr_err("%s Err ISP support only 720P30\n", __func__);
			return -1;
		}

		switch(state->vid_media) {
		case 0: /* DVP */
			WriteCC_array(state, Reg_RAA279971_ISP_DVP);
			break;
		case 1: /* BT656 */
			raa279972_OX01F_read_id(state, info_msg);
			WriteCC_array(state, Reg_RAA279971_ISP_BT656);
			/* RAE10[6] CCIR656 Crop Enable */
			WriteCC_21LE(state, ALIAS_ID_OX01F, 0xAE10, 0x40);
			break;
		case 2: /* MIPIRX */
			WriteCC_array(state, Reg_RAA279971_ISP_MIPI);
			raa279972_9971_reset_mipirx(state, 10); 
			ret = raa279972_9971_mipirx_wait(state, 200);
			break;
		default:
			bk_pr_err("%s Err ISP Invalid media:%d\n", __func__,
				state->vid_media);
			return -1;
		}
	}
	else {
		/* HDMI input */
	
		switch(state->vid_media) {
		case 0: /* DVP */
			bk_pr_err("%s Err HDMI+DVP\n", __func__);
			return -1;

		case 1: /*  SiI9135 (8bit) =>  BT656 */
			raa279972_SIL9135_read_id(state, info_msg);
			WriteCC_array(state, Reg_SIL9135_8bitInit);

			switch(state->vid_format) {
			case AHD_VIDEO_ID_1280X720P30_37M:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_720P30_37M); 
				break;
			case AHD_VIDEO_ID_1280X720P60:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_720P60); 
				break;
			case AHD_VIDEO_ID_1920X1080P30:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_1080P30); 
				break;
			case AHD_VIDEO_ID_1280X720P59_94:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_720P60); 
				break;
			case AHD_VIDEO_ID_1280X720P30_74M: 
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_720P30_74M);
				break;
			case AHD_VIDEO_ID_720X480I60:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_480P);
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_480I);
				break;
			case AHD_VIDEO_ID_720X576I50:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_576P);
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_576I);
				break;
			case AHD_VIDEO_ID_720X480P60:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_480P);
				break;
			case AHD_VIDEO_ID_720X576P50:
				WriteCC_array(state, Reg_RAA279971_HDMI_BT656_576P);
				break;
			default:
				bk_pr_err("%s Err state->vid_format:%d\n",__func__, state->vid_format);
				break;
			}
			raa279972_SIL9135_wait(state, 200);
			break;

		case 2: /* SiI9135 (16bit) => TC358748 => MIPIRX */
			raa279972_SIL9135_read_id(state, info_msg);	   
			WriteCC_array(state, Reg_SIL9135_16bitInit);
			raa279972_TC358748_read_id(state, info_msg);

			switch(state->vid_format) {
			case AHD_VIDEO_ID_1280X720P30_37M:
				WriteCC_multi_array(state, TC358748_720p30_37M);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_720P30_37M);
				break;
			case AHD_VIDEO_ID_1280X720P60:
				WriteCC_multi_array(state, TC358748_720p60);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			case AHD_VIDEO_ID_1920X1080P30:
				WriteCC_multi_array(state, TC358748_1080p30);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_1080P30);
				break;
			case AHD_VIDEO_ID_1280X720P59_94:
				WriteCC_multi_array(state, TC358748_720p60);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			case AHD_VIDEO_ID_1280X720P30_74M: 
				WriteCC_multi_array(state, TC358748_720p30_74M);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_720P30_74M);
				break;
			case AHD_VIDEO_ID_720X480I60:
				WriteCC_multi_array(state, TC358748_480I);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_480I);
				break;
			case AHD_VIDEO_ID_720X576I50:
				WriteCC_multi_array(state, TC358748_576I);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_576I);
				break;
			case AHD_VIDEO_ID_720X480P60:
				WriteCC_multi_array(state, TC358748_480P);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_480P);
				break;
			case AHD_VIDEO_ID_720X576P50:
				WriteCC_multi_array(state, TC358748_576P);
				WriteCC_array(state, Reg_RAA279971_HDMI_MIPIRX_576P);
				break;
			default:
				bk_pr_err("%s Err state->vid_format:%d\n",__func__, state->vid_format);
				break;
			}
			raa279972_SIL9135_wait(state, 200);
			raa279972_9971_reset_mipirx(state, 10); 
			ret = raa279972_9971_mipirx_wait(state, 200);
			if(ret) {
				bk_pr_debug("-------------retry---------------\n");
				raa279972_9971_reset_mipirx(state, 10); 
				ret = raa279972_9971_mipirx_wait(state, 200);
				if(ret)
					bk_pr_err("%s Err 9971 mipirx reset and wait\n", __func__);
			}
			break;

		default:
			bk_pr_err("%s Err HDMI+media:%d\n", __func__, state->vid_media);
			return -1;
		}
	}

#ifdef SUPPORT_8842
	if(tw8842_read_id(state, info_msg) == 0)
		tw8842_init(state); 
#else
	/* disable TW8842 Panel */
	state->panel = 0;
#endif

	//if(state->vid_source == 1)
	//	raa279972_SIL9135_wait(state, 200);

	//if(state->vid_media == 2)
	//	raa279972_9971_mipirx_wait(state, 500); //BK211210  200);

	ret = raa279972_9971_wait_signal(state);
	if(ret) {
#ifdef USE_TESTPATTERN_IF_FAILED
		/* use XTAL
		 * If 9971 does not have VDCLK, we have to use XTAL.
		 * If use XTAL on 1080P30 real video, it has a noise!.
		 */
		if(state->vid_format == 0)
			WriteCC_array(state, Reg_RAA279971_XTAL_37M);
		else
			WriteCC_array(state, Reg_RAA279971_XTAL_74M);

		ReadCC(state, I2C_ID_9971, 0x88, &bTemp);
		bTemp &= 0xF0;
		switch(state->vid_format) {
		case 0:  bTemp |= 0x83; break; //720P30_37
		case 1:  bTemp |= 0x80; break; //720P60
		case 2:  bTemp |= 0x82; break; //1080P30
		case 3:  bTemp |= 0x80; break; //720P59.94
		case 4:  bTemp |= 0x81; break; //720P30_74
		default: bTemp |= 0x83; break; //720P30_37
		}
		WriteCC(state, ALIAS_ID_9971, 0x88, bTemp);

		/* use different test pattern for each channel */
		ReadCC(state, I2C_ID_9971, 0x89, &bTemp);
		bTemp &= 0xF0;
		//switch(chn) {
		//case 0: bTemp |= 0x01; break; /* white black */
		//case 1: bTemp |= 0x02; break; /* Ramp Step1 */
		//case 2: bTemp |= 0x05; break; /* Color Bar */
		//case 3:
		//default:				 break; /* Moving */
		//}
		WriteCC(state, ALIAS_ID_9971, 0x89, bTemp);
								
		bk_pr_info("%s Enable 9971 TestPattern\n", __func__);

		ret  = raa279972_9971_wait_signal(state);
		if(ret) {
			bk_pr_err("%s FAIL 9971 TestPattern\n", __func__);
			DumpRegisters(state);
			return 0;
		}
#else
		DumpRegisters(state);
		return 0;
#endif
	}

	return 0;
}


static int raa279972_set_pixelrate(struct v4l2_subdev *sd, s64 rate);

static int raa279972_download_init_tables(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;

	if(state->is_dummy)
		return 0;

	WriteTW88_array(client, Reg_RAA279972_Init);

	ReadTW88(client, 0xFF, &page);
	switch(state->vid_format) {
	case AHD_VIDEO_ID_1280X720P30_37M:
		WriteTW88_array(client, Reg_RAA279972_720P30_37M_2LANE);
		if(state->vid_source == 2) /* AHD camera */
			WriteTW88_array(client, Reg_RAA279972_AHD_720P30_37M_2LANE);
		break;

	case AHD_VIDEO_ID_1280X720P60:
		WriteTW88_array(client, Reg_RAA279972_720P60_2LANE);
		break;

	case AHD_VIDEO_ID_1920X1080P30:
		WriteTW88_array(client, Reg_RAA279972_1080P_2LANE);
		break;

	case AHD_VIDEO_ID_1280X720P59_94:			  
		WriteTW88_array(client, Reg_RAA279972_720P60_2LANE);
		WriteTW88_array(client, Reg_RAA279972_FscDTO_720p59);
		break;

	case AHD_VIDEO_ID_1280X720P30_74M:
		WriteTW88_array(client, Reg_RAA279972_720P30_74M_2LANE);
		break;

	case AHD_VIDEO_ID_720X480I60:
		WriteTW88_array(client, Reg_RAA279972_480I_1LANE);
		if(state->lanes != 1)
			bk_pr_err("%s 480I support only on 1 Lane!\n", __func__);
		break;
	case AHD_VIDEO_ID_720X576I50:
		WriteTW88_array(client, Reg_RAA279972_576I_1LANE);
		if(state->lanes != 1)
			bk_pr_err("%s 576I support only on 1 Lane!\n", __func__);
		break;
	case AHD_VIDEO_ID_720X480P60:
		WriteTW88_array(client, Reg_RAA279972_480P_2LANE);
		break;
	case AHD_VIDEO_ID_720X576P50:
		WriteTW88_array(client, Reg_RAA279972_576P_2LANE);
		break;

	default:
		bk_pr_err("%s Err invalid state->vid_format:%d\n",
				__func__, state->vid_format); 	
		break;
	}

	if(state->vc != 0x01)
		raa279972_set_virtual_channel(state,state->vc);

	WriteTW88(client, 0xFF, page);

	return 0;
}

/**
 * read video info. on the current mode 
 */
static int raa279972_print_all_current_video_size(struct raa279972_state *state)
{
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;

	/* Add diagnostic code here!!!! */
	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->cch) {
		if(state->vid_source==1) {
			/* HDMI mode. Read SIL9135. If MIPIRX, read TC358748 */
			raa279972_SIL9135_read_video_size(state);
			if(state->vid_media == 2)
				raa279972_TC358748_read_video_size(state);
		}
		/* read 9971 video size */
		raa279972_9971_read_video_size(state);
	}
	
	ret = raa279972_ahd_read_video_size(state);
#ifdef USE_TESTPATTERN_IF_FAILED
	if(ret) {
		bk_pr_err("%s Enable TestPattern\n", __func__);
		raa279972_mipitx_write_TEST_PATTERN(state, 1);
	}
#endif

	raa279972_mipitx_read_pll(state);
	raa279972_mipitx_read_video_size(state);

	return 0;
}

static int raa279972_init_chip_registers(struct raa279972_state *state)
{
	int resolution;
	int vfreq;
	int pclk;

	if(state->is_dummy)
		return 0;

	switch(state->vid_format) {
	case AHD_VIDEO_ID_1280X720P30_37M:	resolution = 720;  vfreq = 30; pclk=37; break;
	case AHD_VIDEO_ID_1280X720P60:		resolution = 720;  vfreq = 60; pclk=74; break;
	case AHD_VIDEO_ID_1920X1080P30:		resolution = 1080; vfreq = 30; pclk=74; break;
	case AHD_VIDEO_ID_1280X720P59_94:	resolution = 720;  vfreq = 59; pclk=59; break;
	case AHD_VIDEO_ID_1280X720P30_74M:	resolution = 720;  vfreq = 30; pclk=74; break;
	default:
		bk_pr_err("%s Err unknown vid_format:%d\n",__func__,state->vid_format);
		return -1;
	}
	bk_pr_debug("%s panel:%d vid_format:%d@%d %dMHz\n",
		__func__, state->panel, resolution, vfreq, pclk);

	raa279972_download_init_tables(state);

	bk_pr_debug("%s End. format:%d\n",__func__, state->vid_format);

	return 0;
}


/*------------------------------------------------------
  clients for AHL comparision board
*/

/**
 *
 * we using the slave mode, with CCH.
 *
 */
static int raa279972_initialise_clients(struct raa279972_state *state)
{
	int ret;

	ret = raa279972_cch_update_remote(state, 1);
	return ret;
}

static void raa279972_unregister_clients(struct raa279972_state *state)
{
	/* nothing to do */
}

/**
 * RAA279972 PLL ----------------------------------------
 */

/**
 * calculate PLL
 * it is only for debugging, s_fmt will overwite these values 
 */
struct RAA279972_PLL {
	int height;
	char field[2];	/* P or I */
	int numerator;
	int denominator;
	int lane;		/* 2 or 1 */

	int pclk;		/* input pclk */
	int n;			/* Pre_divider. N = (R0F2[4:0]+1) */
	int m;			/* Feedback_divider M = (R0F3[7:1]+1)*2 with R0F3[0]=1 */
					/* VCO = 27MHz * M / N */
	int p1div;		/* Post_divider P1Div = (R0F1[4:0]+1)*2 */
					/* Generated PixelClock PXL=VCO/P1Div */
	int pmipi;		/* */
					/* Generated ByteClock BCLK=VCO/(Pmipi*8) for multi-lane */
	char name[20];
};
struct RAA279972_PLL raa279972_pll_table[] = {
	/*input  @1/60 lane	pclk N M	 VCO	P1Div   Pmipi name		 */

	{720,"P",1,30,2,	37125, 1,22,  /*594*/   8*2,  2*8, "720P30_37 UYVY 2"},
	{720,"P",1,30,1,	37125, 1,22,  /*594*/   8*2,  1*8, "720P30_37 UYVY 1"},
		
	{720,"P",1,60,2,	74250, 1,22,  /*594*/   4*2,  1*8, "720P60 UYVU 2"},
	{720,"P",1,60,1,	74250, 1,44, /*1188*/   8*2,  1*8, "720P60 UYVY 1"},

	{1080,"P",1,30,2,	74250, 1,44, /*1188*/   8*2,  2*8, "1080P30 UYVY 2"},
	{1080,"P",1,30,1,	74250, 1,44, /*1188*/   8*2,  1*8, "1080P30 UYVY 1"},

	{720,"P",100,5994,2,74176, 1,22,  /*594*/   4*2,  1*8, "720P59.94 UYVU 2"},
	{720,"P",100,5994,1,74176, 1,44, /*1188*/   8*2,  1*8, "720P59.94 UYVY 1"},

	{720,"P",1,30,2,	74250, 1,22,  /*594*/   4*2,  1*8, "720P30_74 UYVY 2"},
	{720,"P",1,30,1,	74250, 1,44, /*1188*/   8*2,  1*8, "720P30_74 UYVY 1"},

	{480,"P",1,60,2,	27000, 1,16,  /*432*/   8*2,  2*8, "480P UYVY 2"},
	{480,"P",1,60,1,	27000, 1,16,  /*432*/   8*2,  1*8, "480P UYVY 1"},
	{480,"I",1,60,1,	13500, 1,16,  /*432*/  16*2,  2*8, "480I UYVY 1"},

	{576,"P",1,50,2,	27000, 1,16,  /*432*/   8*2,  2*8, "576P UYVY 2"},
	{576,"P",1,50,1,	27000, 1,16,  /*432*/   8*2,  1*8, "576P UYVY 1"},
	{576,"I",1,50,1,	13500, 1,16,  /*432*/  16*2,  2*8, "576I UYVY 1"},

	{0}
};

static void raa279972_set_mipitx_pll(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	char field;
	int n,m;
	int vco=0;
	int p1div,pmipi;
	int pxl, bclk;
	int i;
	u32 numerator, denominator;
	u8 temp0,temp1,temp2,temp3,temp4;

	field = state->format.field == V4L2_FIELD_NONE ? 'P':'I';

	for(i=0; ;i++) {
		if(raa279972_pll_table[i].height==0)
			break;

		if(state->format.height == raa279972_pll_table[i].height
		&& field == raa279972_pll_table[i].field[0]
		&& state->lanes == raa279972_pll_table[i].lane
		) {
			raa279972_convert_interval_100(&state->fi,
				&numerator, &denominator);

			if(raa279972_pll_table[i].numerator == 1) {
				if(numerator != (raa279972_pll_table[i].numerator*100)
				|| denominator != (raa279972_pll_table[i].denominator*100))
					continue;
			}
			else {
				if(numerator != (raa279972_pll_table[i].numerator)
				|| denominator != (raa279972_pll_table[i].denominator))
					continue;
			}

			if(state->format.height == 720) {
				pxl = (int)(state->timings.bt.pixelclock / 1000);
				if(pxl != raa279972_pll_table[i].pclk)
					continue;
			}

			n = raa279972_pll_table[i].n;
			m = raa279972_pll_table[i].m;
			p1div = raa279972_pll_table[i].p1div;
			pmipi = raa279972_pll_table[i].pmipi;

			vco = 27 * m / n;
			pxl = vco / p1div;
			bclk = vco / pmipi;
			break;
		}
	}
	bk_pr_debug("PLL %d%s@%d/%d lane:%d %lldkHz\n", 
		state->format.height,
		state->format.field==V4L2_FIELD_NONE ? "P":"I",
		state->fi.interval.numerator,state->fi.interval.denominator,
		state->lanes,
		state->timings.bt.pixelclock / 1000);
	if(vco==0) {
		bk_pr_debug("	VCO==0\n");
		return;
	}
	bk_pr_debug("	n:%d m:%d vco:%d p1div:%d pxl:%d pmipi:%d bclk:%d\n",
		n,m,vco, p1div/2,pxl, pmipi/8, bclk);

	if(state->is_dummy)
		return;

	WriteTW88(client, 0xFF, 0);
	ReadTW88(client,0xF4, &temp4);
	WriteTW88(client, 0xF4, temp4 | 0x80);

	ReadTW88(client,0xF0, &temp0);
	temp0 &= 0x3F;
	pmipi /= 8;
	switch(pmipi) {
	case 1:
		WriteTW88(client, 0xF0, temp0);
		break;
	case 2:
		WriteTW88(client, 0xF0, temp0 | 0x40);
		break;
	case 4:
		WriteTW88(client, 0xF0, temp0 | 0x80);
		break;
	case 8:
		WriteTW88(client, 0xF0, temp0 | 0xC0);
		break;
	}

	ReadTW88(client,0xF1, &temp1);
	temp1 &= 0xE0;
	WriteTW88(client, 0xF1, temp1 | (p1div/2 -1));
	ReadTW88(client,0xF2, &temp2);
	temp2 &= 0xE0;
	WriteTW88(client, 0xF2, temp2 | (n -1));
	temp3 = 0;
	WriteTW88(client, 0xF3, temp3 | ((m -1) << 1));

	pxl = (int)(state->timings.bt.pixelclock / 1000);
	if(pxl > 27000) {
		m /= 2;
		WriteTW88(client, 0xF3, (temp3 | 0x01) | ((m -1) << 1));
	}

	ReadTW88(client,0xF0, &temp0);
	ReadTW88(client,0xF1, &temp1);
	ReadTW88(client,0xF2, &temp2);
	ReadTW88(client,0xF3, &temp3);
	bk_pr_debug("  =>R0F0:%02x R0F1:%02x R0F2:%02x R0F3:%02x\n",
		temp0,temp1,temp2,temp3);

	ReadTW88(client,0xF4, &temp4);
	WriteTW88(client, 0xF4, temp4 & ~0x80);
}

//---helper-----------------------------------------------------

/**
 * find video index
 *
 * @param pixelclock. if 0, skip.
 *
 * input
 *  state->format.width, state->format.height, state->format.field
 *  state->format.code, state->lanes
 *  state->fi
 * and pixelclock
 *
 * output
 *  table index. (start from 0; for 720P30_37MHz)
 *  for state->vid_format 
 *	  struct raa279972_video_standards *p;
 *	  index = raa279972_find_video_index_by_items(state, 0 or pixelclock);
 *	  p = (struct raa279972_video_standards *)&raa279972_prim_mode_cea[index];
 *	  state->vid_format = p->vid_format;
 *  if failed, 
 *	  return -1.
 */
static int find_video_index_by_items(struct raa279972_state *state, u64 pixelclock)
{
	struct raa279972_video_standards *p;
	int index;
	int found;
	int max;
	u32 numerator, denominator;
	
	u32 width  = state->format.width;
	u32 height = state->format.height; 
	u32 interlaced = (state->format.field == V4L2_FIELD_NONE ? 0:1);
	u32 pixelformat = (state->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? V4L2_PIX_FMT_BGR24 : V4L2_PIX_FMT_UYVY);
	u32 lanes = state->lanes;

	bk_pr_debug("%s search %dx%d%s %d/%dfps %lldHz format:%x lane:%d\n",
		__func__,
		width,height,interlaced ? "I":"P",
		state->fi.interval.numerator, state->fi.interval.denominator,
		pixelclock,
		pixelformat,lanes);

	raa279972_convert_interval_100(&state->fi,
			&numerator, &denominator);

	max = ARRAY_SIZE(raa279972_prim_mode_cea);
	max -=1;
	for(index=0; index < max; index++) {
		p = (struct raa279972_video_standards *)&raa279972_prim_mode_cea[index];
		found=0;

		if(width == p->timings.bt.width
		&& height == p->timings.bt.height
		&& interlaced == p->timings.bt.interlaced)
			found=1;

		if(found) {
			//if(pixelformat && (pixelformat != p->pixelformat))
			//	found=0;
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
			bk_pr_debug("%s found index:%d %d/%d %lldHz\n",
				__func__,index,numerator,denominator,pixelclock);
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

	max = ARRAY_SIZE(raa279972_prim_mode_cea);
	max -=1;
	for(index=0; index < max; index++) {
		p = (struct raa279972_video_standards *)&raa279972_prim_mode_cea[index];
		found=0;
		if(width == p->timings.bt.width
		&& height == p->timings.bt.height
		&& interlaced == p->timings.bt.interlaced)
			found=1;

		if(found) {
			//if(pixelformat && (pixelformat != p->pixelformat))
			//  found=0; 
			if(lanes && (lanes != p->mipi_lane))
				found=0;

			if(numerator != (p->numerator)
			|| denominator != (p->denominator))
				found=0;
		}

		if(found) {
			bk_pr_debug("%s found index:%d %d/%d\n",
				__func__,index,numerator,denominator);
			return index;
		}
	}

	bk_pr_err("%s return -1, max was %d\n", __func__, max);
	return -1;
}

/**
 * fill dv_timing without pixelclock.
 * it will be called if user did not use '--set-dv-bt-timings'
 */
static int raa279972_fill_dv_timings_wo_pixelclock(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	struct raa279972_video_standards *pVideoTable;
	int index;

	if (!timings) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	//bk_pr_debug("%s @%d/%d %lldHz\n",__func__,
	//	state->fi.interval.numerator,state->fi.interval.denominator,
	//	state->timings.bt.pixelclock);

	/* Note: On dummy, do not use pixelclock */
	index = find_video_index_by_items(state, 0);
	if(index == -1) {
		bk_pr_err("%s can not findout. %dx%d%s %d/%d %s %dLane\n",
			__func__,
			state->format.width, state->format.height, 
			state->format.field == V4L2_FIELD_NONE ? "P":"I",
			state->fi.interval.numerator, state->fi.interval.denominator,
			state->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? "BGR24":"UYVY",
			state->lanes);
		return -EINVAL; 
	}

	pVideoTable = (struct raa279972_video_standards *)&raa279972_prim_mode_cea[index];
	//bk_pr_debug("%s find_video_index:%d %s\n",__func__, index, pVideoTable->desc);
	*timings = pVideoTable->timings;

	bk_pr_debug("%s timings %dx%d %lldHz\n",__func__, 
		timings->bt.width, timings->bt.height, timings->bt.pixelclock);

	return 0;
}

/**
 * check supportable video timings.
 */
#if 0 
static int raa279972_ahd_check_video_timings(struct raa279972_state *state,
					  const struct v4l2_dv_timings *timings)
{
	const struct raa279972_ahd_video_standards *stds =
		raa279972_ahd_video_standards;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(raa279972_ahd_video_standards); i++) {
		if (!v4l2_match_dv_timings(timings, &stds[i].timings, 
				250000, false))
			continue;
		break;
	}

	if (i >= ARRAY_SIZE(raa279972_ahd_video_standards)) {
		bk_pr_err("%s %dx%d i:%d pol:%x %lluHz hfp:%d vfp:%d vsync:%d vbp:%d\n", 
			__func__,
			timings->bt.width,timings->bt.height,
			timings->bt.interlaced, 
			timings->bt.polarities,
			timings->bt.pixelclock,
			timings->bt.hfrontporch,
			timings->bt.vfrontporch,
			timings->bt.vsync,
			timings->bt.vbackporch);

		return -EINVAL;
	}
	return 0;
}
#endif

#if 0 
/**
 * fill rough dv_timings.
 * removed to support 720P59.54.
 */
static void raa279972_fill_optional_dv_timings(struct v4l2_dv_timings *timings)
{
	v4l2_find_dv_timings_cap(timings, &raa279972_ahd_timings_cap,
				 250000, NULL, NULL);
}
#endif


//---Download Table --------------------------------

/**
 * download chip registers for AFE(CVBS)
 */
static int raa279972_mipi_update_afe(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	raa279972_mipitx_reset(state, 0);
	if(state->curr_norm & V4L2_STD_525_60) {
		bk_pr_debug("%s NTSC\n",__func__);
		if(state->lanes == 2)
			WriteTW88_array(client, Reg_RAA279972_NTSC_2LANE);
		else
			WriteTW88_array(client, Reg_RAA279972_NTSC_1LANE);
	}
	else {
		bk_pr_debug("%s PAL\n",__func__);
		if(state->lanes == 2)
			WriteTW88_array(client, Reg_RAA279972_PAL_2LANE);
		else
			WriteTW88_array(client, Reg_RAA279972_PAL_1LANE);
	}
	if(state->vc != 0x01)
		raa279972_set_virtual_channel(state,state->vc);
	raa279972_mipitx_reset(state, 1);

	raa279972_wait_stable_std(state);
	raa279972_wait_signal_afe(state);
	
	raa279972_set_pixelrate(&state->sd, 13500000);
	raa279972_set_mipitx_pll(state);

	return 0;
}

/**
 * download chip registers for AHD(AHL)
 */
static int raa279972_mipi_update_ahd(struct raa279972_state *state)
{
	static const struct v4l2_dv_timings cea720P30_37M = V4L2_DV_BT_CEA_1280X720P30_37M;
	static const struct v4l2_dv_timings cea720P60	  = V4L2_DV_BT_CEA_1280X720P60;
	static const struct v4l2_dv_timings cea1080P30	  = V4L2_DV_BT_CEA_1920X1080P30;
	static const struct v4l2_dv_timings cea720P59_94  = V4L2_DV_BT_CEA_1280X720P59_94;
	static const struct v4l2_dv_timings cea720P30_74M = V4L2_DV_BT_CEA_1280X720P30;
	struct raa279972_video_standards *pVideoTable;
	int index;
	int vid_format;
	int ret;

	if(state->is_dummy)
		return 0;

	bk_pr_debug("%s\n",__func__);
	
	index = find_video_index_by_items(state,state->timings.bt.pixelclock);
	if(index == -1) {
		bk_pr_err("%s can not findout. %dx%d%s %d/%d %s %dLane\n",
			__func__, 
			state->format.width, state->format.height,
			state->format.field == V4L2_FIELD_NONE ? "P":"I",
			state->fi.interval.numerator, state->fi.interval.denominator,
			state->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? "BGR24":"UYVY",
			state->lanes);
		return 0; /*return -EINVAL;*/
	}
	pVideoTable = (struct raa279972_video_standards *)&raa279972_prim_mode_cea[index]; 
	vid_format = pVideoTable->vid_format;

	if(state->vid_format == vid_format)
		return 0;

	if(vid_format > AHD_VIDEO_ID_1280X720P30_74M) {
		bk_pr_err("%s Invalid format:%d\n", __func__, vid_format);
		return 0; /*return -EINVAL;*/
	}

	state->vid_format = vid_format;
	switch(vid_format) {
	case AHD_VIDEO_ID_1280X720P30_37M:
		state->timings = cea720P30_37M;
		state->fi.interval.numerator = 100;
		state->fi.interval.denominator = 3000;
		break;
	case AHD_VIDEO_ID_1280X720P60:
		state->timings = cea720P60;
		state->fi.interval.numerator = 100;
		state->fi.interval.denominator = 6000;
		break;
	case AHD_VIDEO_ID_1920X1080P30:
		state->timings = cea1080P30;
		state->fi.interval.numerator = 100;
		state->fi.interval.denominator = 3000;
		break;
	case AHD_VIDEO_ID_1280X720P59_94:
		state->timings = cea720P59_94;
		state->fi.interval.numerator = 100;
		state->fi.interval.denominator = 5994;
		break;
	case AHD_VIDEO_ID_1280X720P30_74M:
		state->timings = cea720P30_74M;
		state->fi.interval.numerator = 100;
		state->fi.interval.denominator = 3000;
		break;
	default:
		bk_pr_err("%s Invalid format:%d\n",__func__, state->vid_format);
		state->timings = cea720P30_37M;
		state->fi.interval.numerator = 100;
		state->fi.interval.denominator = 3000;
		return 0; /*return -EINVAL;*/
	}
	state->format.width = state->timings.bt.width;
	state->format.height = state->timings.bt.height;

	bk_pr_vid_info(state, __func__, 0);

	raa279972_set_pixelrate(&state->sd, state->timings.bt.pixelclock);
	raa279972_set_mipitx_pll(state);
	
	ret = raa279972_download_init_tables(state);
	if (ret) {
		bk_pr_err("%s Fail raa279972_download_init_tables()\n",__func__);
		return -EINVAL;
	}

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->cch) {
		ret = raa279972_cch_update_remote(state, 0);
		if (ret) {
			bk_pr_err("%s Fail initialise_clients()\n",__func__);
			return -EINVAL;
		}
	}
	raa279972_ahd_calibration(state);

	raa279972_mipitx_reset_onoff(state);
	raa279972_print_all_current_video_size(state); 

	return 0;
}

/**
 * =============================================================================
 * V4L2 Interface
 * =============================================================================
 */

/** 
 * -----------------------------------------------------------------------------
 * v4l2_subdev_internal_ops
 * -----------------------------------------------------------------------------
 */

/**
 * @see registered 
 */
static int raa279972_ops_csi2_registered(struct v4l2_subdev *sd)
{
	bk_pr_debug("%s Registered %s (%s)", __func__, "AHL", sd->name);
	return 0;
}

static const struct v4l2_subdev_internal_ops raa279972_csi2_internal_ops = {
	.registered = raa279972_ops_csi2_registered,
};

/**
 * ------------------------------------------------------
 * Subdev module and controls
 * ------------------------------------------------------
 */

/**
 * set pixelrate for RCAR_CSI2
 */
static int raa279972_set_pixelrate(struct v4l2_subdev *sd, s64 rate)
{
	struct v4l2_ctrl *ctrl;

	bk_pr_debug("%s rate:%lld\n", __func__,rate);

	ctrl = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_PIXEL_RATE);
	if (!ctrl)
		return -EINVAL;

	return v4l2_ctrl_s_ctrl_int64(ctrl, rate);
}

/**
 * test pattern 
 */
static const char * const ctrl_test_pattern_menu[] = {
	"Disabled",
	"Enable"
};

/**
 * vid menu = state->vid_source*3+state->vid_media
 * if(state->vid_source == 2)
 *	discard ctrl_9971_menu[]
 */
static const char * const ctrl_9971_menu[] = {
	"ISP+DVP",
	"ISP+BT656",
	"ISP+MIPIRX",
	"HDMI+DVP",
	"HDMI+BT656",
	"HDMI+MIPIRX",
	"AHD+DVP",
	"AHD+BT656",
	"AHD+MIPIRX"
};

/**
 * control BRIGHTNESS,CONTRAST,SATURATION,HUE and TestPattern.
 * @see s_ctrl 
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev1 -l
 *	v4l2-ctl -d /dev/v4l-subdev1 -L
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=1
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=1
 */
static int raa279972_ops_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct raa279972_state *state = raa279972_ctrl_to_state(ctrl);
	int ret;

	if(ctrl->id == V4L2_CID_PIXEL_RATE)
		/* ReadOnly, To update, use raa279972_set_pixelrate() */
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_BRIGHTNESS:
		raa279972_ie_write_BRIGHTNESS(state, (u8)ctrl->val);
		break;
	case V4L2_CID_CONTRAST:
		raa279972_ie_write_CONTRAST(state, (u8)ctrl->val);
		break;
	case V4L2_CID_SATURATION:
		raa279972_ie_write_SATURATION(state, (u8)ctrl->val);
		break;
	case V4L2_CID_HUE:
		raa279972_ie_write_HUE(state, (u8)ctrl->val);
		break;
	case V4L2_CID_SHARPNESS:
		raa279972_ie_write_SHARPNESS(state, (u8)ctrl->val);
		break;

	case V4L2_CID_TEST_PATTERN:
		//bk_pr_err("@@@ V4L2_CID_TEST_PATTERN %d\n", (u8)ctrl->val);
		raa279972_mipitx_write_TEST_PATTERN(state, (u8)ctrl->val);
		raa279972_mipitx_reset(state,0);
		raa279972_mipitx_reset(state,1);
		break;

	/* update on includes/uapi/linux/v4l2-controls.h */
	case V4L2_CID_9971_CFG: 
		if(state->input == RAA279972_PORT_AFE) {
			bk_pr_err("%s Invalid state->input=%d\n", __func__, state->input);
			return -EINVAL;
		}

		if(ctrl->val != (state->vid_source*3+state->vid_media)) {
			if(ctrl->val)
				state->vid_source = ctrl->val / 3;
			else
				state->vid_source = 0;
			state->vid_media = ctrl->val % 3;
			
			if(state->vid_source == 2)
				state->cch = 0;
			else {
				ret = raa279972_cch_update_remote(state, 0);
				if(ret) { 
					bk_pr_err("%s Err %s %s\n", __func__,
						(state->vid_source==0) ? "ISP": \
						(state->vid_source==2) ? "AHD":"HDMI",
						state->vid_media==0 ? "DVP": \
						state->vid_media==1 ? "BT656":"MIPIRX");
					return -EINVAL;
				}
			}
			bk_pr_debugxx("V4L2_CID_9971_CFG %s %s\n",
				(state->vid_source==0) ? "ISP": \
				(state->vid_source==2) ? "AHD":"HDMI",
				state->vid_media==0 ? "DVP": \
				state->vid_media==1 ? "BT656":"MIPIRX");

			raa279972_ahd_calibration(state);
			raa279972_mipitx_reset_onoff(state); 
			raa279972_print_all_current_video_size(state);
		}
		break;

	default:
		return -EINVAL;
	}
	return 0;
}

static const struct v4l2_ctrl_ops raa279972_ctrl_ops = {
	.s_ctrl = raa279972_ops_s_ctrl,
};

static int raa279972_init_controls(struct raa279972_state *state)
{
	v4l2_ctrl_handler_init(&state->ctrl_hdl, 8);

	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_PIXEL_RATE, 1, INT_MAX, 1, 1);

	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_BRIGHTNESS, 0,255, 1, 128);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_CONTRAST, 0,255, 1, 128);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_SATURATION, 0,255, 1, 128);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_HUE, 0,63, 1, 32);

	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_SHARPNESS, 0,15, 1, 0);

	v4l2_ctrl_new_std_menu_items(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_TEST_PATTERN, ARRAY_SIZE(ctrl_test_pattern_menu)-1,
		0, 0, ctrl_test_pattern_menu);

	v4l2_ctrl_new_std_menu_items(&state->ctrl_hdl, &raa279972_ctrl_ops,
		V4L2_CID_9971_CFG, ARRAY_SIZE(ctrl_9971_menu)-1,
		0, (state->vid_source*3) + state->vid_media, 
		ctrl_9971_menu);

	state->sd.ctrl_handler = &state->ctrl_hdl;
	if (state->ctrl_hdl.error) {
		bk_pr_err("%s:%d Err\n",__func__, __LINE__);
		v4l2_ctrl_handler_free(&state->ctrl_hdl);
		return state->ctrl_hdl.error;
	}
	return v4l2_ctrl_handler_setup(&state->ctrl_hdl);
}

/**
 * -----------------------------------------------------------------------------
 * v4l2_subdev_core_ops
 * -----------------------------------------------------------------------------
 */

/**
 * @see .reset
 */ 
static int raa279972_ops_core_reset(struct v4l2_subdev *sd, u32 val)
{
	struct raa279972_state *state = sd_to_state(sd);

	bk_pr_debug("%s sd name[%s] grp_id:0x%x val:%d\n",
		__func__, sd->name, sd->grp_id, val);

	raa279972_sw_reset(state);
	return 0;
}
 
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
/**
 * @see .g_register
 */
static int raa279972_ops_core_g_register(struct v4l2_subdev *sd, struct v4l2_dbg_register *reg)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(state->is_dummy) {
		reg->val =0xBF;
		return 0;
	}

	if(reg->match.addr != RAA279972_I2C_IO) {
		bk_pr_debug("%s addr:0x%x name:%s\n",__func__,reg->match.addr,reg->match.name); 
		return -EINVAL;
	}
	if(reg->size != 1) {
		bk_pr_debug("%s size %d\n",__func__, reg->size);
		return -EINVAL;
	}

	ReadTW88(client, (u8)reg->reg, (u8 *)&reg->val);
	reg->val &= 0x00FF;
	return 0;
}

/**
 * @see .s_register 
 */
static int raa279972_ops_core_s_register(struct v4l2_subdev *sd, const struct v4l2_dbg_register *reg)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	if(reg->match.addr != RAA279972_I2C_IO) {
		bk_pr_debug("%s addr:0x%x name:%s\n",__func__,reg->match.addr,reg->match.name); 
		return -EINVAL;
	}
	if(reg->size != 1) {
		bk_pr_debug("%s size %d\n",__func__, reg->size);
		return -EINVAL;
	}

	WriteTW88(client, (u8)reg->reg, (u8)reg->val);
	return 0;
}
#endif

/**
 * @see .s_power 
 */
static int raa279972_ops_core_s_power(struct v4l2_subdev *sd, int on)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);

	bk_pr_debug("%s on:%d\n",__func__, on);

	if(state->is_dummy)
		return 0;

	raa279972_mipitx_power(state, on);

	/* Add for FieldOrder */
	if(on && state->input == RAA279972_PORT_AFE) {
#if 0 //please validate. I assume miptrx_reset.
		raa279972_sw_reset(state);
#else
		raa279972_mipitx_reset_onoff(state);
#endif
	}
	return 0;
}

static const struct v4l2_subdev_core_ops raa279972_core_ops = {
	.reset = raa279972_ops_core_reset,
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
	.g_register = raa279972_ops_core_g_register,
	.s_register = raa279972_ops_core_s_register,
#endif
	.s_power	= raa279972_ops_core_s_power,

//---unused-----------------------------------------
//  int (*log_status)(struct v4l2_subdev *sd);
//  int (*s_io_pin_config)(struct v4l2_subdev *sd, size_t n,
//					  struct v4l2_subdev_io_pin_config *pincfg);
//  int (*init)(struct v4l2_subdev *sd, u32 val);
//  int (*load_fw)(struct v4l2_subdev *sd);
//  int (*s_gpio)(struct v4l2_subdev *sd, u32 val);
//  long (*ioctl)(struct v4l2_subdev *sd, unsigned int cmd, void *arg);
//#ifdef CONFIG_COMPAT
//  long (*compat_ioctl32)(struct v4l2_subdev *sd, unsigned int cmd,
//				   unsigned long arg);
//#endif
//  int (*interrupt_service_routine)(struct v4l2_subdev *sd,
//					   u32 status, bool *handled);
//  int (*subscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//				   struct v4l2_event_subscription *sub);
//  int (*unsubscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//				 struct v4l2_event_subscription *sub);
//--------------------------------------------
};

/** 
 * -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 * -----------------------------------------------------------------------------
 */

/**
 * @see .s_routing 
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'	 for AFE
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'	 for AHD
 */
static int raa279972_ops_s_routing(struct v4l2_subdev *sd, u32 input, u32 output, u32 config)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	struct i2c_client *client = state->client;
	int ret = 0;

	if(input >= RAA279972_PORT_CSI2) {
		pr_err("%s input %d too big\n",__func__,input);
		return -EINVAL;
	}	

	mutex_lock(&state->mutex);
	if(state->input != input) {
		state->input = input;
		if(state->is_dummy == 0) {
			raa279972_mipitx_reset(state, 0);
			if(state->input == RAA279972_PORT_AFE) {
				bk_pr_debug("%s AHD2AFE\n",__func__);
				WriteTW88_array(client, Reg_RAA279972_AFE2AHD);
			}
			else {
				bk_pr_debug("%s AFE2AHD\n",__func__);
				WriteTW88_array(client, Reg_RAA279972_AFE2AHD);
			}
			raa279972_mipitx_reset(state, 1);
		}
	}
	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @see g_routing 
 * command: v4l2-ctl -d /dev/v4l-subdev1 --g-routing
 *
 * example:
 *  0 -> 2 [1]
 *  1 -> 2 [1]
 */
static int raa279972_ops_g_routing(struct v4l2_subdev *sd, u32 *input, u32 *output, u32 *config)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);

	if(input==NULL
	|| output==NULL
	|| config==NULL) {
		pr_err("%s: FAIL\n", __func__);
		return -EINVAL;
	}

	*input = state->input;
	*output = RAA279972_CSI2_SOURCE;
	*config = 1;

	return 0;
}

/**
 * @see g_std 
 * VIDIOC_G_STD
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-standard
 *
 * example:
 *  v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
 *  v4l2-ctl -d /dev/v4l-subdev1 -S
 */
static int raa279972_ops_afe_g_std(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);

	if(state->input != RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__); 
		return -ENOIOCTLCMD;
	}

	*std = state->curr_norm;

	bk_pr_debug("%s norm:%x %s\n", __func__,
		(unsigned int)state->curr_norm, 
		state->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");

	return 0;
}

/**
 * @see s_std 
 * VIDIOC_S_STD
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
 */
static int raa279972_ops_afe_s_std(struct v4l2_subdev *sd, v4l2_std_id std)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);

	if(state->input != RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	state->curr_norm = std;

	bk_pr_debug("%s norm:%x %s\n", __func__,
		(unsigned int)state->curr_norm, 
		state->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");

	return 0;
}

/**
 * @see querystd 
 * VIDIOC_QUERYSTD
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard
 */
static int raa279972_ops_afe_querystd(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	u32 signal;
	int ret;

	if(state->input != RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	mutex_lock(&state->mutex);

	if (state->streaming) {
		ret = -EBUSY;
		goto unlock;
	}
	if(state->is_dummy) {
		*std = state->curr_norm;
		ret = 0;
		goto unlock;
	}

	ret = raa279972_afe_status(state, &signal, std);
	if(ret==0 && signal==V4L2_IN_ST_NO_SIGNAL) {
		bk_pr_debug("%s VDLoss 0x%llx->0x%x\n",__func__, *std, V4L2_STD_UNKNOWN);
		*std = V4L2_STD_UNKNOWN;
	}
unlock:
	mutex_unlock(&state->mutex);

	return ret;
}

/**
 * @see g_tvnorms 
 * VIDIOC_ENUMSTD
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
 * v4l2-ctl -d /dev/v4l-subdev1 --list-standards
 */
static int raa279972_ops_afe_g_tvnorms(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);

	if(state->input != RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	*norm = V4L2_STD_ALL;
	return 0;
}

/**
 * @see g_input_status 
 * VIDIOC_ENUMINPUT
 *
 * caller rvin_enum_input() on rcar-v4l2.c
 * that is linked on vidioc_enum_input		= rvin_enum_input
 *
 * v4l2-ctl -n
 * v4l2-ctl -d /dev/video0 -n
 *
 * ioctl: VIDIOC_ENUMINPUT
 *	  Input	   : 0
 *	  Name		: Camera
 *	  Type		: 0x00000002 (Camera)
 *	  Audioset	: 0x00000000
 *	  Tuner	   : 0x00000000
 *	  Standard	: 0x0000000000000000 ()
 *	  Status	  : 0x00000000 (ok)
 *	  Capabilities: 0x00000000 (not defined)
 */
static int raa279972_ops_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	int ret;

	mutex_lock(&state->mutex);
	if(state->input == RAA279972_PORT_AFE)
		ret = raa279972_afe_status(state, status, NULL);
	else {
		ret = raa279972_ahd_has_signal(state);
		if(ret) *status = V4L2_IN_ST_NO_SIGNAL;
		else	*status = 0;
		ret = 0;
	}
	mutex_unlock(&state->mutex);

	bk_pr_debug("%s ret:%d status:0x%x\n", __func__, ret, *status);
	
	return ret;
}

/**
 * @see s_stream 
 *
 * BKNote: Do not add 
 *		  raa279972_mipitx_reset(state,0);
 *		  raa279972_mipitx_reset(state,1);
 *  It generates the below errors	 
 *	  rcar-csi2 feab0000.csi2: Transfer error, restarting CSI-2 receiver. 
 *		  status:0d13a009 err_status:f005
 *		  status:555b9009 err_status:6
 *		  status:4573b009 err_status:f
 *	  
 *		  [15:12] overflow interrupt of asynchronous FIFO.
 *		  [3:0] SOTSYNCHS3..SOTSYNCHS0. non-synchronizable SOT during HS reception.  
 */
static int raa279972_ops_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	int pic_height;
	int ret;

	bk_pr_debug("%s sd name[%s] enable:%d\n",
		__func__, sd->name, enable);

	mutex_lock(&state->mutex);
	state->streaming = enable;

	if(state->input == RAA279972_PORT_AFE) {
		if(enable) {
			/*All SD, 219ms on R389[]=0x10*/
			//raa279972_mipitx_wait_mipi_on(state, 500);

			raa279972_hvctr_sync(state, 1);
		}
		else {
			raa279972_hvctr_sync(state, 0);
		}
	}
	else {
		if(enable) {
			ret = raa279972_mipitx_wait_mipi_on(state, 500);
			if(ret == 0) {
				ret = raa279972_mipitx_wait_pic_height(state, 500);
				if(ret == 0) {
					pic_height = raa279972_mipitx_pic_height(state);
					if(state->is_dummy == 0)
						bk_pr_debug("9972 PIC_HEIGHT=%d\n", pic_height);
				}
			}
		}
	}

	mutex_unlock(&state->mutex);
	return 0;
}

/**
 * @see g_frame_interval
 * format: --get-subdev-fps [<pad>]
 * VIDIOC_SUBDEV_G_FRAME_INTERVAL
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fps [<pad>]
 */
static int raa279972_ops_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	if(state->input == RAA279972_PORT_AFE) {
		if(state->curr_norm & V4L2_STD_525_60) {
			fi->interval.numerator = 1; 
			fi->interval.denominator = 60;
		}
		else {
			fi->interval.numerator = 1;
			fi->interval.denominator = 50;
		}
		bk_pr_debug("In %s @%d/%d\n", __func__,
			fi->interval.numerator,
			fi->interval.denominator);
		return 0;
	}

	if(state->is_dummy) {
		fi->interval.numerator = state->fi.interval.numerator;
		fi->interval.denominator = state->fi.interval.denominator;

		bk_pr_debug("In %s @%d/%d\n", __func__,
			fi->interval.numerator,
			fi->interval.denominator);
		return 0;
	}

	if (raa279972_ahd_has_signal(state)) {
		bk_pr_warning("%s No Signal\n", __func__);
		fi->interval.numerator = state->fi.interval.numerator;
		fi->interval.denominator = state->fi.interval.denominator;
		return -ENOLINK;
	}

	fi->interval.numerator = state->fi.interval.numerator;
	fi->interval.denominator = state->fi.interval.denominator;

	bk_pr_debug("In %s @%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator);

	return 0;
}

/**
 * set frame per sec.
 * @see s_frame_interval
 * format:  --set-subdev-fps pad=<pad>,fps=<fps>
 * VIDIOC_SUBDEV_S_FRAME_INTERVAL
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=5,fps=30
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=5,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=5,fps=59.94
 *
 * or
 * media-ctl -V command with fps
 *	media-ctl -V "'raa279972 0-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
 *	media-ctl -V "'raa279972 0-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
 *	media-ctl -V "'raa279972 0-003d AHL':2 [fmt:UYVY8_1X16/1920x1080 field:none @1/30]"
 *	media-ctl -V "'raa279972 0-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @100/5994]"
 */
static int raa279972_ops_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	u32 numerator,denominator;
	u32 old_numerator, old_denominator;	 
	int ret;

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	bk_pr_debug("%s pad:%d %d/%d\n",__func__,
		fi->pad,
		fi->interval.numerator,fi->interval.denominator);

	if(state->input == RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	/* convert 1000/59940, 1001/6000 to 100/5994 */
	raa279972_convert_interval_100(fi,
			&numerator, &denominator);

	//bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
	//	fi->interval.numerator,
	//	fi->interval.denominator,
	//	numerator,
	//	denominator);

	if(state->fi.interval.numerator == 1) {
		old_numerator = state->fi.interval.numerator * 100;
		old_denominator = state->fi.interval.denominator * 100;
	}
	else {
		old_numerator = state->fi.interval.numerator;
		old_denominator = state->fi.interval.denominator;
	}

	if(numerator == old_numerator
	&& denominator == old_denominator) {
		bk_pr_debug("%s skip same fps %d/%d\n", 
			__func__, fi->interval.numerator, fi->interval.denominator);
		return 0;
	}

	state->fi.interval.numerator = numerator;
	state->fi.interval.denominator = denominator;

	if(state->format.width==1280 && state->format.height==720) {
		if(denominator == 3000) {
			state->vid_format = AHD_VIDEO_ID_1280X720P30_37M;
			/* BKFYI We can not support 720P30_74MHz with this method.
			 * use '--set-dv-bt-timings' if you wand 720P30_74MHz. 
			*/
		} else if(denominator == 6000) {
			state->vid_format = AHD_VIDEO_ID_1280X720P60;
		} else if(denominator == 5994) {
			state->vid_format = AHD_VIDEO_ID_1280X720P59_94;
		} else {
			bk_pr_err("%s Err %d/%d on %dx%d\n",
				__func__,
				numerator,denominator,
				state->format.width, state->format.height);
			return -EINVAL;
		}
	} else if(state->format.width==1920 && state->format.height==1080) {
		if(denominator == 3000) {
			state->vid_format = AHD_VIDEO_ID_1920X1080P30;
		} else {
			bk_pr_err("%s Err %d/%d on %dx%d\n",
				__func__,
				numerator,denominator,
				state->format.width, state->format.height);
			return -EINVAL;
		}
	}
	else {
		bk_pr_err("%s Err %d/%d on %dx%d\n",
			__func__,
			numerator,denominator,
			state->format.width, state->format.height);
		return -EINVAL;
	}

	bk_pr_vid_info(state, __func__, 0);

	raa279972_set_pixelrate(&state->sd, state->timings.bt.pixelclock);
	raa279972_set_mipitx_pll(state);

	ret = raa279972_download_init_tables(state);
	if (ret) {
		bk_pr_err("%s Fail raa279972_download_init_tables()\n",__func__);
		return 1;
	}

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->cch) {
		ret = raa279972_cch_update_remote(state, 0);
		if (ret) {
			bk_pr_err("%s Fail initialise_clients()\n",__func__);
			return 1;
		}
	}
	
	raa279972_ahd_calibration(state);
	raa279972_mipitx_reset_onoff(state);
	raa279972_print_all_current_video_size(state); 

	return 0;
}

/**
 * query dv_timings.
 * current code reads the AHL Mode register that is assigned by S_FMT.
 *
 * To detect, use below steps.
 * 1. Save Current values.
 * 2. Set Trial mode value. (720P60->1080P30->720P30_37M->720P30_74M->720P59.94)
 * 3. Check Status. 
 * 4. If found, fill dv_timings, restore the saved values.
 * 5. Go back to step2 with ohter modes.
 * 6. If all mode is failed, restore the saved value, and then return -ENOLINK.
 *
 * It will take long, and complicate....
 */
static int raa279972_query_dv_timings_internal(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	int index;

	if (!timings) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	if(state->input == RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	if (raa279972_ahd_has_signal(state)) {
		bk_pr_warning("%s No Signal\n", __func__);
		return -ENOLINK;
	}

	timings->type = V4L2_DV_BT_656_1120;

	index = raa279972_read_ahd_video_index(state);
	*timings = raa279972_ahd_video_standards[index].timings;

	/* removed for 59.94 */
	//--raa279972_fill_optional_dv_timings(timings);

	return 0;
}

/**
 * @see query_dv_timings
 *
 * command
 *  v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
 *
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings query	
 *
 *
 * media-ctl --get-dv "'raa279972 0-003d AHL':2"
 *  executes
 *	  raa279972_ops_query_dv_timings and
 *	  raa279972_ops_g_dv_timings
 *
 * return 
 *  -ENOLINK
 *  -ENOLCK
 *  -ERANGE
 *  0
 */
static int raa279972_ops_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	int ret;

	if(state->input != RAA279972_PORT_AHD) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	if(state->is_dummy) {
		ret = raa279972_fill_dv_timings_wo_pixelclock(sd, timings); 
		if(ret)
			bk_pr_err("%s fail raa279972_fill_dv_timings_wo_pixelclock\n",__func__);
			/* Note: Return 0 for the future action, ex, s_frame_interval */
		return 0;
	}

	if (raa279972_ahd_has_signal(state) ==0)	{
		bk_pr_debug("%s:%d FoundSignal at current!\n",__func__,__LINE__);
		return raa279972_query_dv_timings_internal(sd, timings);
	}

	bk_pr_warning("%s NoSignal!\n",__func__);
	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	return -ENOLCK;
	/**
	 * If it is failed, and return 0, it will report below messages.
	 *  v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
	 *  [   62.081009] raa279972_query_dv_timings NoSignal!
	 *		  Active width: 0
	 *		  Active height: 0
	 *		  Total width: 0
	 *		  Total height: 0
	 *		  Frame format: progressive
	 *		  Polarities: -vsync -hsync
	 *		  Pixelclock: 0 Hz
	 *		  Horizontal frontporch: 0
	 *		  Horizontal sync: 0
	 *		  Horizontal backporch: 0
	 *		  Vertical frontporch: 0
	 *		  Vertical sync: 0
	 *		  Vertical backporch: 0
	 *		  Standards:
	 *		  Flags:
	 *
	 * If it returns -ENOLINK,
	 *  VIDIOC_QUERY_DV_TIMINGS: failed: Link has been severed
	 *
	 * If it returns -ENOLCK,
	 *  VIDIOC_QUERY_DV_TIMINGS: failed: No locks available
	 *
	 * If it was "state->input==4", and return -ENOIOCTLCMD,
	 *  VIDIOC_QUERY_DV_TIMINGS: failed: Inappropriate ioctl for device
	 *
	 */
}

/**
 * @g_dv_timings
 * VIDIOC_G_DV_TIMINGS
 * command: 
 *  v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings 
 *  
 * example
 *  v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings 
 *  DV timings:
 *	  Active width: 1280
 *	  Active height: 720
 *	  Total width: 1650
 *	  Total height: 750
 *	  Frame format: progressive
 *	  Polarities: +vsync +hsync
 *	  Pixelclock: 37125000 Hz (30.00 frames per second)
 *	  Horizontal frontporch: 110
 *	  Horizontal sync: 40
 *	  Horizontal backporch: 220
 *	  Vertical frontporch: 5
 *	  Vertical sync: 5
 *	  Vertical backporch: 20
 *	  Standards: CTA-861
 *	  Flags: framerate is reduced by 1/1.001
 *
 */
static int raa279972_ops_g_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);

	if(state->input != RAA279972_PORT_AHD) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}
	bk_pr_debug("%s\n",__func__);

	*timings = state->timings;
	return 0;
}

/**
 * Set DV TIMINGS
 * @see s_dv_timings
 * VIDIOC_S_DV_TIMINGS
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=[0..4]
 */
static int raa279972_ops_s_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	struct v4l2_bt_timings *bt;
	int ret;

	if (!timings) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}
	if(state->input == RAA279972_PORT_AFE) {
		bk_pr_invalid_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	bk_pr_debug("%s %dx%d%s %lldHz HFPorch:%d\n",__func__,
		timings->bt.width, timings->bt.height,
		timings->bt.interlaced ? "I":"P",
		timings->bt.pixelclock,
		timings->bt.hfrontporch
		);

	state->timings = *timings;
	bt = &timings->bt;
	
	if(bt->width==1280 && bt->height==720) {
		if(bt->pixelclock == 37125000) {
			state->vid_format = AHD_VIDEO_ID_1280X720P30_37M;
			state->fi.interval.numerator = 100;
			state->fi.interval.denominator = 3000;
		} else if(bt->pixelclock == 74250000) {
			if(bt->hfrontporch == 1760) {
				state->vid_format = AHD_VIDEO_ID_1280X720P30_74M;
				state->fi.interval.numerator = 100;
				state->fi.interval.denominator = 3000;
			}
			else {
				state->vid_format = AHD_VIDEO_ID_1280X720P60;
				state->fi.interval.numerator = 100;
				state->fi.interval.denominator = 6000;
			}
		} else if(bt->pixelclock == 74176000) { 
			state->vid_format = AHD_VIDEO_ID_1280X720P59_94;  
			state->fi.interval.numerator = 100;
			state->fi.interval.denominator = 5994;
		} else {
			bk_pr_err("%s Err %lldHz on %dx%d\n",
				__func__,
				bt->pixelclock,
				bt->width, bt->height);
			return -EINVAL;
		}
	} else if(bt->width==1920 && bt->height==1080) {
		if(bt->pixelclock == 74250000) {
			state->vid_format = AHD_VIDEO_ID_1920X1080P30;
			state->fi.interval.numerator = 100;
			state->fi.interval.denominator = 3000;
		} else {
			bk_pr_err("%s Err %lld on %dx%d\n",
				__func__,
				bt->pixelclock,
				bt->width, bt->height);
			return -EINVAL;
		}
	}
	else {
		bk_pr_err("%s Err %lld on %dx%d\n",
			__func__,
			bt->pixelclock,
			bt->width, bt->height);
		return -EINVAL;
	}
	bk_pr_vid_info(state, __func__, 0);

	state->format.width = bt->width;
	state->format.height = bt->height;

	raa279972_set_pixelrate(&state->sd, state->timings.bt.pixelclock);
	raa279972_set_mipitx_pll(state);

	ret = raa279972_download_init_tables(state);
	if (ret) {
		bk_pr_err("%s Fail raa279972_download_init_tables()\n",__func__);
		return -EINVAL;
	}

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->cch) {
		ret = raa279972_cch_update_remote(state, 0);
		if (ret) {
			bk_pr_err("%s Fail initialise_clients()\n",__func__);
			return -EINVAL;
		}
	}
	raa279972_ahd_calibration(state);
	raa279972_mipitx_reset_onoff(state);
	raa279972_print_all_current_video_size(state);

	return 0;
}

/**
 * @see g_mbus_config: get supported mediabus configurations 
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev1 --g-mbus
 *	  CSI2_DPHY noncontinous vc0 1,2lanes
 */
static int raa279972_ops_g_mbus_config(struct v4l2_subdev *sd,
					struct v4l2_mbus_config *cfg)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);

	memset(cfg, 0, sizeof(struct v4l2_mbus_config));

	cfg->type = V4L2_MBUS_CSI2_DPHY;

	switch(state->clock) {
	case 1:
		cfg->flags = V4L2_MBUS_CSI2_CONTINUOUS_CLOCK;
		break;
	case 2:
		cfg->flags = V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;
		break;
	default: /* 0*/
		cfg->flags = 0;
		break;
	}

	if(state->vc & 0x01) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_0;
	if(state->vc & 0x02) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_1;
	if(state->vc & 0x04) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_2;
	if(state->vc & 0x08) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_3;

	switch(state->lanes) {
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
		cfg->flags |= V4L2_MBUS_CSI2_LANES; 
		break;
	default:
		break;
	}

	bk_pr_debug("%s cfg->flags:0x%x vc:0x%x lanes:%d\n",
		__func__,cfg->flags, state->vc, state->lanes);

	return 0;
}

/**
 * @see s_mbus_config: set a certain media bus configuration.
 *
 * mbus_config is defined as
 *	  type flags
 *  type = 0:Unknown 1:Parallel, 2:BT656,.. 5:CSI2_DPHY.
 *  flags on CSI2   = [9:8]:CLOCK, [7:4]:VC, [3..0]:LANE
 *
 * command
 * v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 531'	0x213 for VC0+2Lane
 * v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 529'	0x211 for VC0+1Lane
 *
 *
 */
static int raa279972_ops_s_mbus_config(struct v4l2_subdev *sd,const struct v4l2_mbus_config *cfg)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	int old_value;

	bk_pr_debug("s_mbus type:0x%x flags:0x%x\n", cfg->type, cfg->flags); 

	if(cfg->type != V4L2_MBUS_CSI2_DPHY) {
		bk_pr_err("s_mbus Err NOT CSI2_DPHY\n");
		return 0;
	}

	if(cfg->flags & V4L2_MBUS_CSI2_CONTINUOUS_CLOCK)
		state->clock = 1;
	else if(cfg->flags & V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK)
		state->clock = 2;

	if(cfg->flags & V4L2_MBUS_CSI2_CHANNELS) {
		state->vc = 0x00;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_0)  state->vc |= 0x01;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_1)  state->vc |= 0x02;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_2)  state->vc |= 0x04;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_3)  state->vc |= 0x08;
	}

	if(cfg->flags & V4L2_MBUS_CSI2_LANES) {
		old_value = state->lanes;
		state->lanes = 1;
		if(cfg->flags & V4L2_MBUS_CSI2_2_LANE)  state->lanes++;
		if(cfg->flags & V4L2_MBUS_CSI2_3_LANE)  state->lanes++;
		if(cfg->flags & V4L2_MBUS_CSI2_4_LANE)  state->lanes++;

		if(state->lanes > 2) {
			bk_pr_err("%s Invalid state->lanes:%d\n", __func__, state->lanes);
			state->lanes = 2;
		}
		if(old_value != state->lanes) {
			bk_pr_vid_info(state, __func__, 0);

			raa279972_set_pixelrate(&state->sd, state->timings.bt.pixelclock);
			raa279972_set_mipitx_pll(state);

			raa279972_download_init_tables(state);
			//BKFYI: skip cch_update, ahd_calibration...
			raa279972_mipitx_reset_onoff(state);
		}
	}

	bk_pr_debug("%s cfg->flags:0x%x vc:0x%x lanes:%d\n",
		__func__,cfg->flags, state->vc, state->lanes);

	return 0;
}

static const struct v4l2_subdev_video_ops raa279972_video_ops = {
	.s_routing		= raa279972_ops_s_routing,
	.g_routing		= raa279972_ops_g_routing,
	.g_std			= raa279972_ops_afe_g_std,
	.s_std			= raa279972_ops_afe_s_std,
	.querystd		 = raa279972_ops_afe_querystd,
	.g_tvnorms		= raa279972_ops_afe_g_tvnorms,
	.g_input_status   = raa279972_ops_g_input_status,
	.s_stream		 = raa279972_ops_s_stream,
	.g_frame_interval = raa279972_ops_g_frame_interval,
	.s_frame_interval = raa279972_ops_s_frame_interval,
	.s_dv_timings	 = raa279972_ops_s_dv_timings,
	.g_dv_timings	 = raa279972_ops_g_dv_timings,
	.query_dv_timings = raa279972_ops_query_dv_timings,
	.g_mbus_config	= raa279972_ops_g_mbus_config,
	.s_mbus_config	= raa279972_ops_s_mbus_config,
//---unused-----------------------------------------
//  int (*s_crystal_freq)(struct v4l2_subdev *sd, u32 freq, u32 flags);
//  int (*s_std_output)(struct v4l2_subdev *sd, v4l2_std_id std);
//  int (*g_std_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
//  int (*g_tvnorms_output)(struct v4l2_subdev *sd, v4l2_std_id *std);
//  int (*g_pixelaspect)(struct v4l2_subdev *sd, struct v4l2_fract *aspect);
//  int (*g_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//  int (*s_parm)(struct v4l2_subdev *sd, struct v4l2_streamparm *param);
//  int (*s_rx_buffer)(struct v4l2_subdev *sd, void *buf,  unsigned int *size);
//--------------------------------------------
};

/** 
 * -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 * -----------------------------------------------------------------------------
 */

/**
 * @see enum_mbus_code
 * VIDIOC_SUBDEV_ENUM_MBUS_CODE
 * command:
 *  --list-subdev-mbus-codes <pad>
 * example:
 * v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-mbus-codes
 *  ioctl: VIDIOC_SUBDEV_ENUM_MBUS_CODE (pad=0)
 *	  0x200f: MEDIA_BUS_FMT_UYVY8_1X16
 *
 */
static int raa279972_ops_enum_mbus_code(struct v4l2_subdev *sd,
			struct v4l2_subdev_pad_config *cfg,
			struct v4l2_subdev_mbus_code_enum *code)
{
	bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
		__func__, code->pad, code->index, code->code, code->which);

	if(code->index == 0)
		code->code = MEDIA_BUS_FMT_UYVY8_2X8;
	else if(code->index == 1)
		code->code = MEDIA_BUS_FMT_UYVY8_1X16;
	//BKFYI.
	//  HW can support RGB, but driver is not ready.
	//  Just Hide RGB.
	//---else if(code->index == 1)
	//---	code->code = MEDIA_BUS_FMT_RGB888_1X24;
	else
		return -EINVAL;
	return 0;
}

/**
 * @see enum_frame_size
 * VIDIOC_ENUM_FRAMESIZES
 * command: 
 *	--list-subdev-framesizes pad=<pad>,code=<code>
 *
 * example:
 *  v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-framesizes pad=0,code=0
 *  ioctl: VIDIOC_SUBDEV_ENUM_FRAME_SIZE (pad=0)
 *	  Size Range: 1280x720 - 1280x720
 *	  Size Range: 1280x720 - 1280x720
 *	  Size Range: 1920x1080 - 1920x1080
 *	  Size Range: 1280x720 - 1280x720
 *	  Size Range: 1280x720 - 1280x720
 *	  Size Range: 720x480 - 720x480
 *	  Size Range: 1280x720 - 1280x720
 *	  Size Range: 720x576 - 720x576
 *	  Size Range: 640x480 - 640x480
 */
static int raa279972_ops_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	struct v4l2_dv_timings timings;
	int index = fse->index; // + 1;

	if(state->input == RAA279972_PORT_AFE) {
		switch(fse->index) {
		case 0:
			index = AHD_VIDEO_ID_720X480I60;
			break;
		case 1:
			index = AHD_VIDEO_ID_720X576I50;
			break;
		default:
			return -EINVAL;
		}
	}

	if(index >= AHD_VIDEO_ID_MAX)
		return -EINVAL;

	timings = raa279972_ahd_video_standards[index].timings;
	
	fse->min_width = timings.bt.width;
	fse->max_width = timings.bt.width;
	fse->min_height = timings.bt.height;
	fse->max_height = timings.bt.height;

	return 0;
}

/**
 * @see .enum_frame_interval
 *
 * VIDIOC_ENUM_FRAMEINTERVALS
 * commend: 
 *	--list-subdev-frameintervals pad=<pad>,width=<w>,height=<h>,code=<code>
 * v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-frameintervals pad=0,width=1280,height=1080,code=200f
 * v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-frameintervals pad=0
 *  ioctl: VIDIOC_SUBDEV_ENUM_FRAME_INTERVAL (pad=0)
 *		  Interval: 0.033s (30.000 fps)
 *		  Interval: 0.017s (60.000 fps)
 *		  Interval: 0.033s (30.000 fps)
 *		  Interval: 0.017s (59.940 fps)
 *		  Interval: 0.033s (30.000 fps)
 *		  Interval: 0.017s (60.000 fps)
 *		  Interval: 0.020s (50.000 fps)
 *		  Interval: 0.067s (15.000 fps)
 *		  Interval: 0.017s (60.000 fps)
 */
static int raa279972_ops_enum_frame_interval(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_frame_interval_enum *fie)
{
	struct raa279972_state *state = v4l2_get_subdevdata(sd);
	struct v4l2_dv_timings timings;
	int index = fie->index;

	if(state->input == RAA279972_PORT_AFE) {
		switch(fie->index) {
		case 0:
			index = AHD_VIDEO_ID_720X480I60;
			break;
		case 1:
			index = AHD_VIDEO_ID_720X576I50;
			break;
		default:
			return -EINVAL;
		}
	}

	if(index >= AHD_VIDEO_ID_MAX)
		return -EINVAL;

	timings = raa279972_ahd_video_standards[index].timings;
	
	fie->interval.numerator = raa279972_ahd_video_standards[index].numerator;
	fie->interval.denominator = raa279972_ahd_video_standards[index].denominator;

	return 0;
}

/**
 * @see get_fmt get output format
 * VIDIOC_G_FMT
 * VIDIOC_SUBDEV_G_FMT
 * command: 
 *	media-ctl --get-v4l2 "'raa279972 2-003d AHL':2"
 *		[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 2
 *	   ioctl: VIDIOC_SUBDEV_G_FMT (pad=2)
 *		  Width/Height	  : 1280/720
 *		  Mediabus Code	 : 0x200f (MEDIA_BUS_FMT_UYVY8_1X16)
 *		  Field			 : None
 *		  Colorspace		: Rec. 709
 *		  Transfer Function : Default (maps to Rec. 709)
 *		  YCbCr/HSV Encoding: Default (maps to Rec. 709)
 *		  Quantization	  : Default (maps to Limited Range)
 *
 * To read the front video information, use pad number 0..3
 *  dmesg -c
 *  v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 0
 *	  ioctl: VIDIOC_SUBDEV_G_FMT (pad=0)
 *	  VIDIOC_SUBDEV_G_FMT: failed: Invalid argument
 *
 *  dmesg -c
 *	  raa279972_ops_get_format Active pad:0
 *	  9971 1280x720@30 37MHz total:1650x750 on 8bit BUS
 *	  9974 total:1650x750 8bit BUS
 */
static int raa279972_ops_get_format(struct v4l2_subdev *sd,
			struct v4l2_subdev_pad_config *cfg,
			struct v4l2_subdev_format *sdformat)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	struct v4l2_mbus_framefmt *mbusformat;

	bk_pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}

	if(state->is_dummy) {
		sdformat->format = state->format;
		bk_pr_mbus_framefmt(state, __func__, &sdformat->format);
		return 0;
	}

	if(state->input == RAA279972_PORT_AHD) {
		/* To read HW, use query */
		/* For debug, read HW and print current video informations */
		if(sdformat->pad == RAA279972_PORT_AHD && state->vid_source == 1) {
			raa279972_SIL9135_read_video_size(state);
			if(state->vid_media == 2)
				raa279972_TC358748_read_video_size(state);	
		}
		raa279972_9971_read_video_size(state);
		raa279972_ahd_read_video_size(state);
	}

	if(sdformat->pad != RAA279972_CSI2_SOURCE)
		/* only port2 can have a correct return value */
		return -EINVAL;

	sdformat->format = state->format;
	bk_pr_mbus_framefmt(state, __func__, &sdformat->format);

	return 0;
}

/**
 * @see set_fmt set output format.
 * VIDIOC_S_FMT
 * command: 
 *	media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1280x720 field:none]"
 *	media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1920x1080 field:none]"
 *
 * with fps
 *	media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
 *	media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
 *	media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1920x1080 field:none @1/30]"
 *	media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1280x720 field:none @100/5994]"
 *
 * If user using [... @1/30], it executes two ops.
 *  raa279972_ops_set_format() and then,
 *  raa279972_ops_s_frame_interval()
 * I will not take care the invalid combinations.
 *
 *
 * If you want to assign, use below.
 * 
 * method1: use --set-dv-bt-timings.
 * ex:
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=[0..4]
 *  0:720P30_37MHz, 1:720P60, 2:1080P30, 3:720P59.94 4:720P30_74MHz
 *
 * method2: use --set-subdev-fps, and then use "media-ctl -V"
 * ex:
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=5,fps=30
 *  media-ctl -V "'raa279972 0-003d AHL':5 [fmt:UYVY8_1X16/1280x720 field:none]
 *
 */
static int raa279972_ops_set_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_bt_timings *bt;
	struct v4l2_dv_timings timings;
	int ret;
	struct v4l2_mbus_framefmt old_format;
	
	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		bk_pr_debug("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		bk_pr_debug("%s %s pad:%d %dx%d code:0x%x field:0x%x\n",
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

	if(sdformat->pad != RAA279972_CSI2_SOURCE) {
		pr_err("%s EINVAL\n",__func__);
		return -EINVAL;
	}

	bk_pr_mbus_framefmt(state, __func__, &sdformat->format);

	if(sdformat->format.code != MEDIA_BUS_FMT_UYVY8_2X8
	&& sdformat->format.code != MEDIA_BUS_FMT_UYVY8_1X16) {
		bk_pr_err("%s Invalid code (0x%04x)\n", __func__, sdformat->format.code);
		return -EINVAL;
	}

	if(state->input == RAA279972_PORT_AFE) {
		state->format = sdformat->format;
		ret = raa279972_mipi_update_afe(state);
		return ret;
	}

	/**
	 * BKFYI. If we used raa279972_ops_s_dv_timings(), we already updates the HW.
	 * we do not need to update HW
	 */

	if(state->format.width == sdformat->format.width
	&& state->format.height == sdformat->format.height
	&& state->format.code == sdformat->format.code
	&& state->format.field == sdformat->format.field) {
		bk_pr_debug("%s skip same format %dx%d%s %s on %d/%d %dlane\n",
			__func__,
			state->format.width,state->format.height,
			state->format.field==V4L2_FIELD_NONE ? "P":"I",
			code_to_str(state->format.code),
			state->fi.interval.numerator, state->fi.interval.denominator,
			state->lanes);
		return 0;
	}
	bk_pr_debug("%s Update %dx%d%s %s -> %dx%d%s %s on %d/%d %dlane\n",
		__func__,
		state->format.width,state->format.height,
		state->format.field==V4L2_FIELD_NONE ? "P":"I",
		code_to_str(state->format.code),

		sdformat->format.width,sdformat->format.height,
		sdformat->format.field==V4L2_FIELD_NONE ? "P":"I",
		code_to_str(sdformat->format.code),

		state->fi.interval.numerator, state->fi.interval.denominator,
		state->lanes);

	old_format = state->format;
	state->format = sdformat->format;
	/** input
	 *  state->format.width, state->format.height, 
	 *  state->format.field, state->format.code, 
	 *  state->lanes, state->fi
	 * without pixelclock
	 *
	 * so, we can not support 720P59.94 with SET_FORMAT method.
	 * Use v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=4
	 */
	ret=raa279972_fill_dv_timings_wo_pixelclock(sd, &timings);	
	if(ret) {
		bk_pr_err("%s fail raa279972_fill_dv_timings_wo_pixelclock\n",__func__);
		/* Note: Return 0 for the future action, ex, s_frame_interval */
		state->format = old_format;
		return 1;
	}
	state->timings = timings;

	bt = &state->timings.bt; 
	bk_pr_debug("%s pixelclock:%lldHz\n",__func__,state->timings.bt.pixelclock);

	/** input
	 *  state->format.width, state->format.height, 
	 *  state->format.field, state->format.code, 
	 *  state->lanes, state->fi
	 * with state->timings.bt.pixelclock
	 */
	ret = raa279972_mipi_update_ahd(state);

	return ret;
}

/**
 * @see dv_timings_cap get the dv timings capabilities 
 * VIDIOC_DV_TIMINGS_CAP
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings-cap 2
 *
 * DV timings capabilities:
 *	  Minimum Width: 720
 *	  Maximum Width: 1920
 *	  Minimum Height: 480
 *	  Maximum Height: 1080
 *	  Minimum PClock: 13500000
 *	  Maximum PClock: 74250000
 *	  Standards: CTA-861, DMT
 *	  Capabilities: Progressive
 */
static int raa279972_ops_dv_timings_cap(struct v4l2_subdev *sd,
					   struct v4l2_dv_timings_cap *cap)
{
	*cap = raa279972_ahd_timings_cap;
	return 0;
}

/**
 * list supp. standard dv timings
 * @see enum_dv_timings 
 * format: --list-dv-timings [<pad>]
 * VIDIOC_ENUM_DV_TIMINGS
 * command: 
 *	 v4l2-ctl -d /dev/v4l-subdev1 --list-dv-timings 2
 *
 *	  0   1280x720P   37125000Hz 30.00fps
 *	  1   1280x720P   74250000Hz 60.00fps
 *	  2   1920x1080P  74250000Hz 30.00fps
 *	  3   1280x720P   74176000Hz 59.94fps
 *	  4   1280x720P   74250000Hz 30.00fps
 *	  5   720x480I	13500000Hz 59.94fps for NTSC
 *	  6   720x576I	13500000Hz 50.00fps for PAL
 *	  7   640x480P	25175000Hz 59.94fps for Invalid
 */
static int raa279972_ops_enum_dv_timings(struct v4l2_subdev *sd,
					struct v4l2_enum_dv_timings *enum_timings)
{
	int index = enum_timings->index;
	if(index >= AHD_VIDEO_ID_MAX)
		return -EINVAL;

	enum_timings->timings = raa279972_ahd_video_standards[index].timings;
	return 0;
}

/**
 * for rcsi2_get_active_lanes() on Yocto 5.1.0
 *
 * @see raa279972_ops_g_mbus_config()
 */
static int raa279972_ops_get_mbus_config(struct v4l2_subdev *sd,
					unsigned int pad,
					struct v4l2_mbus_config *cfg)
{
	struct raa279972_state *state = raa279972_sd_to_state(sd);

	memset(cfg, 0, sizeof(struct v4l2_mbus_config));

	cfg->type = V4L2_MBUS_CSI2_DPHY;

	switch(state->clock) {
	case 1: 
		cfg->flags = V4L2_MBUS_CSI2_CONTINUOUS_CLOCK;
		break;
	case 2:
		cfg->flags = V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;
		break;
	default: /* 0 */
		cfg->flags = 0;
		break;
	}

	if(state->vc & 0x01) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_0;
	if(state->vc & 0x02) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_1;
	if(state->vc & 0x04) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_2;
	if(state->vc & 0x08) cfg->flags |= V4L2_MBUS_CSI2_CHANNEL_3;

	switch(state->lanes) {
	case 1:
		cfg->flags |= V4L2_MBUS_CSI2_1_LANE; 
		break;
	case 2:
		cfg->flags |= V4L2_MBUS_CSI2_2_LANE; 
		break;
	case 3:
		cfg->flags |= V4L2_MBUS_CSI2_3_LANE; 
		break;
	case 4:
		cfg->flags |= V4L2_MBUS_CSI2_4_LANE; 
		break;
	default: /* 0 */
		break;
	}

	bk_pr_debug("%s pad:%d cfg->flags:0x%x vc:0x%x lanes:%d\n",
		__func__, pad, cfg->flags, state->vc, state->lanes);

	return 0;
}

static const struct v4l2_subdev_pad_ops raa279972_pad_ops = {
	.enum_mbus_code	  = raa279972_ops_enum_mbus_code,
	.enum_frame_size	 = raa279972_ops_enum_frame_size,
	.enum_frame_interval = raa279972_ops_enum_frame_interval,
	.get_fmt			 = raa279972_ops_get_format,
	.set_fmt			 = raa279972_ops_set_format,
	.dv_timings_cap	  = raa279972_ops_dv_timings_cap,
	.enum_dv_timings	 = raa279972_ops_enum_dv_timings,
	/* for rcsi2_get_active_lanes() on Yocto 5.1.0 */
	.get_mbus_config	 = raa279972_ops_get_mbus_config,

//---unused-----------------------------------------
//  int (*init_cfg)(struct v4l2_subdev *sd,
//			struct v4l2_subdev_pad_config *cfg);
//  int (*get_selection)(struct v4l2_subdev *sd,
//				 struct v4l2_subdev_pad_config *cfg,
//				 struct v4l2_subdev_selection *sel);
//  int (*set_selection)(struct v4l2_subdev *sd,
//				 struct v4l2_subdev_pad_config *cfg,
//				 struct v4l2_subdev_selection *sel);
//  int (*get_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//  int (*set_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//#ifdef CONFIG_MEDIA_CONTROLLER
//  int (*link_validate)(struct v4l2_subdev *sd, 
//				struct media_link *link,struct v4l2_subdev_format *source_fmt,
//				 struct v4l2_subdev_format *sink_fmt);
//#endif /* CONFIG_MEDIA_CONTROLLER */
//  int (*get_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,struct v4l2_mbus_frame_desc *fd);
//  int (*set_frame_desc)(struct v4l2_subdev *sd, unsigned int pad,struct v4l2_mbus_frame_desc *fd);
//--------------------------------------------
};

/**
 * -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 * -----------------------------------------------------------------------------
 */
static const struct v4l2_subdev_ops raa279972_ops = {
	.core = &raa279972_core_ops,
	.video = &raa279972_video_ops,
	.pad = &raa279972_pad_ops,
};

/**
 * ------------------------------------------------------
 * Media Operations
 * ------------------------------------------------------
 */
static const struct media_entity_operations raa279972_media_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

/**
 * ------------------------------------------------------
 * Device Tree
 * ------------------------------------------------------
 */

/**
 * read device tree
 * see r8a77980-es2-v3hsk-9972.dts for V3HSK WS2.0
 *  or r8a77980-v3hsk-9972.dts	 for V3HSK WS1.0
 *
 * for debug message, use "dmesg -c"
 *
 * raa279974_parse_dt Name:raa279972@3D
 * ahl,debug=<1>
 * panel=<1080>
 * vid.source=0
 * vid.media=1
 * vid.format=0
 * cch=1
 * ep.port:0 name:port@0
 * ep.port:2 name:port@2
 * raa279972_parse_dt state->tx.lane is 2
 * raa279972 source:ISP media:BT656 format:720p30 lane:2
 */
static int raa279972_parse_dt(struct raa279972_state *state)
{
	struct i2c_client *client = state->client;
	bool found = false;
	struct v4l2_fwnode_endpoint v4l2_ep;
	int temp;

	struct device_node *np = client->dev.of_node;
	struct device_node *endpoint = NULL;
	struct of_endpoint ep;

	bk_pr_debug("%s Name:%s\n",__func__, np->full_name);

	state->sd_fwnode = of_fwnode_handle(np);

	//example to read is-dummy from DTB
	//if (of_property_read_u32(state->dev->of_node, "ahl,is-dummy", &temp) ==0) {
	//	if(state->is_dummy != temp) {
	//		if(state->is_dummy)
	//			bk_pr_debug("%s Note. read is-dummy:%d, but ignore\n", __func__, temp);
	//		else {
	//			pr_info("%s ***enable dummy to debug***\n",__func__);
	//			state->is_dummy = 1;
	//		}
	//	}
	//}

	if(of_property_read_u32(np, "ahl,debug", &state->debug) ==0)
		bk_pr_debug("ahl,debug=<%d>\n", state->debug);
	if(of_property_read_u32(np, "panel", &state->panel) ==0)
		bk_pr_debug("panel=<%d>\n", state->panel);	

	if (of_property_read_u32(np, "vid.source", &state->vid_source)==0)
		bk_pr_debug("  vid.source=%d\n",state->vid_source);
	if (of_property_read_u32(np, "vid.media", &state->vid_media)==0)
		bk_pr_debug("  vid.media=%d\n",state->vid_media);
	if (of_property_read_u32(np, "vid.format", &state->vid_format)==0)
		bk_pr_debug("  vid.format=%d\n",state->vid_format);

	for_each_endpoint_of_node(state->dev->of_node, endpoint) {
		of_graph_parse_endpoint(endpoint, &ep);

		of_node_get(endpoint);
		state->endpoints[ep.port] = endpoint;
		bk_pr_debug("ep.port:%d name:%s\n", 
			ep.port, endpoint->parent->full_name);

		if (ep.port == RAA279972_PORT_CSI2) {
			/* read data-lanes = <1 2>; or <1 2 3 4>;*/
			v4l2_ep.bus_type = V4L2_MBUS_CSI2_DPHY;
			v4l2_fwnode_endpoint_parse(of_fwnode_handle(endpoint), &v4l2_ep);

			state->lanes = v4l2_ep.bus.mipi_csi2.num_data_lanes;
			bk_pr_debug("%s state->tx.lane is %d\n",__func__, state->lanes);
		}
		found = true;
	}
	if(found)
		bk_pr_vid_info(state, __func__, 1);
#if 0
		bk_pr_info("raa279972 source:%s media:%s format:%s lane:%d\n",
			(state->vid_source == 0) ? "ISP": (state->vid_source == 2) ? "AHD" : "HDMI",
			(state->vid_media == 0) ? "DVP" : \
			(state->vid_media == 1) ? "BT656" : "MIPIRX", 
			(state->vid_format == 0) ? "720p30" : \
			(state->vid_format == 1) ? "720p60" : \
			(state->vid_format == 2) ? "1080p30" : "Unknown",
			state->lanes);
#endif
	return found ? 0 : -ENODEV;
}

static void raa279972_dt_cleanup(struct raa279972_state *state)
{
	unsigned int i;

	for (i = 0; i < RAA279972_PORT_MAX; i++)
		of_node_put(state->endpoints[i]);
}

/**
 * ------------------------------------------------------
 * probe
 * ------------------------------------------------------
 */
static int raa279972_probe(struct i2c_client *client,
			const struct i2c_device_id *id)
{
	struct raa279972_state *state;
	int ret;

	bk_pr_debug("\n");
	printk(KERN_ERR "raa279972_probe\n");
	bk_pr_debug(" client name [%s] addr:0x%x adapter->name[%s]\n", 
		client->name, client->addr, client->adapter->name);

	/* Check if the adapter supports the needed features */
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		pr_info("**Renesas raa279972_probe failed**");
		return -EIO;
	}

	state = kzalloc(sizeof(struct raa279972_state), GFP_KERNEL);
	if (state == NULL) {
		pr_err("%s ENOMEM\n",__func__);
		return -ENOMEM;
	}
	mutex_init(&state->mutex);
	atomic_set(&state->use_count, 0);

	state->dev = &client->dev;
	state->client = client;
	i2c_set_clientdata(client, state);

	state->clock = 2; /* for V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK */
	state->vc = 0x01; /* for V4L2_MBUS_CSI2_CHANNEL_0 */
	state->lanes = 2; /* for V4L2_MBUS_CSI2_1_LANE + V4L2_MBUS_CSI2_2_LANE */

	v4l_info(client, "chip find @ %02x(8bit:%02x) (%s)\n",
		client->addr, client->addr << 1, client->adapter->name);

	state->is_dummy = 0;
	ret = raa279972_check_chip_id(state);
	if (ret) {
		dev_err(&client->dev, "raa279972 check chip id failed\n");
		goto err_free_mutex;
	}

	/* read device tree ..*/
	ret = raa279972_parse_dt(state);
	if (ret) {
		dev_err(&client->dev, "raa279972 parse error\n");
		goto err_free_mutex;
	}

	ret=raa279972_init_chip_registers(state); 
	if (ret) {
		bk_pr_err("Fail init_chip_registers()\n");
		goto err_cleanup_dt;
	}

	/* BKFYI: (state->vid_source == 2), AHD does not support CCH */
	if(state->vid_source != 2) {
		ret = raa279972_initialise_clients(state);
		if (ret) {
			bk_pr_err("Fail initialise_clients()\n");
			goto err_cleanup_dt;
		}
	}
	raa279972_ahd_calibration(state);
	
	raa279972_mipitx_reset_onoff(state); 
	raa279972_wait_video_lock_status(state, 250); //BK240117
	raa279972_print_all_current_video_size(state); 

	state->streaming = false;
	state->curr_norm = V4L2_STD_NTSC;	//for AFE
	state->afe_field = 1;				//for AFE
	state->input = RAA279972_PORT_AHD;

	state->timings = raa279972_ahd_video_standards[state->vid_format].timings;
	state->fi.interval.numerator = raa279972_ahd_video_standards[state->vid_format].numerator;
	state->fi.interval.denominator = raa279972_ahd_video_standards[state->vid_format].denominator;
	state->format.width = state->timings.bt.width;
	state->format.height = state->timings.bt.height;
	state->format.code = MEDIA_BUS_FMT_UYVY8_2X8;
	state->format.field = V4L2_FIELD_NONE;
	state->format.colorspace = V4L2_COLORSPACE_REC709;
	state->aspect_ratio.numerator = 16;
	state->aspect_ratio.denominator = 9;

	v4l2_subdev_init(&state->sd, &raa279972_ops);
	state->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	state->sd.owner = client->dev.driver->owner;	//or, =state->dev->driver->owner;
	state->sd.dev = &client->dev;					//or, =state->dev;
	v4l2_set_subdevdata(&state->sd, state);
	snprintf(state->sd.name, sizeof(state->sd.name), "%s %d-%04x %s",
		state->dev->driver->name,
		i2c_adapter_id(state->client->adapter),
		state->client->addr, "AHL"/*identity*/);
	state->sd.entity.function = MEDIA_ENT_F_UNKNOWN;		//for CSI2
	state->sd.entity.function = MEDIA_ENT_F_ATV_DECODER;	//for AFE
	state->sd.entity.function = MEDIA_ENT_F_IO_DTV;			/**< for AHD */
	state->sd.entity.ops = &raa279972_media_ops;
	state->sd.internal_ops = &raa279972_csi2_internal_ops;
	bk_pr_debug("state->sd.name:%s\n",state->sd.name);

	state->sd.fwnode = of_fwnode_handle(state->endpoints[RAA279972_PORT_CSI2]);
	state->pads[0].flags = MEDIA_PAD_FL_SINK;
	state->pads[1].flags = MEDIA_PAD_FL_SINK;
	state->pads[2].flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&state->sd.entity,
			RAA279972_CSI2_NR_PADS,
			state->pads);
	if (ret) {
		pr_err("Fail media_entity_pads_init()\n");
		goto err_cleanup_clients; 
	}

	ret = raa279972_init_controls(state);
	if (ret) {
		pr_err("Fail init_controls()\n");
		goto err_cleanup_media;
	}
	ret = v4l2_async_register_subdev(&state->sd);
	if (ret) {
		pr_err("Fail v4l2_async_register_subdev()\n");
		goto err_free_ctrl;
	}

	raa279972_set_pixelrate(&state->sd, state->timings.bt.pixelclock);
#ifdef USE_TESTPATTERN_IF_FAILED
	if(raa279972_check_video_lock_status(state)) {
		bk_pr_err("%s Enable TestPattern\n", __func__);
		raa279972_mipitx_write_TEST_PATTERN(state, 1);
	}
#endif
	pr_info("Finish raa279972_probe\n");

	return 0;

err_free_ctrl:
	v4l2_ctrl_handler_free(&state->ctrl_hdl);
err_cleanup_media:
	media_entity_cleanup(&state->sd.entity);
err_cleanup_clients:
	raa279972_unregister_clients(state);
err_cleanup_dt:
	raa279972_dt_cleanup(state);
err_free_mutex:
	mutex_destroy(&state->mutex);
	kfree(state);

	return ret;
}

static int raa279972_remove(struct i2c_client *client)
{
	struct raa279972_state *state = i2c_get_clientdata(client);

	v4l2_async_unregister_subdev(&state->sd);
	v4l2_ctrl_handler_free(&state->ctrl_hdl);
	media_entity_cleanup(&state->sd.entity);
	raa279972_unregister_clients(state);
	raa279972_dt_cleanup(state);
	mutex_destroy(&state->mutex);
	kfree(state);
	return 0;
}

#ifdef CONFIG_PM_SLEEP
static int raa279972_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct raa279972_state *state = i2c_get_clientdata(client);

	if(state->is_dummy)
		return 0;

	raa279972_mipitx_power(state, 0);

	return 0;
}

static int raa279972_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct raa279972_state *state = i2c_get_clientdata(client);

	if(state->is_dummy)
		return 0;

	raa279972_mipitx_power(state, 1);

	return 0;
}

static const struct dev_pm_ops raa279972_pm_ops = {
	SET_LATE_SYSTEM_SLEEP_PM_OPS(raa279972_suspend, raa279972_resume)
};
#endif

static const struct i2c_device_id raa279972_id[] = {
	{ "raa279972", 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, raa279972_id);

static const struct of_device_id raa279972_of_table[] = {
	{ .compatible = "raa,raa279972", },
	{ }
};
MODULE_DEVICE_TABLE(of, raa279972_of_table);

static struct i2c_driver raa279972_driver = {
	.driver = {
		.name = "raa279972",
#ifdef CONFIG_PM_SLEEP
		.pm = &raa279972_pm_ops,
#endif
		.of_match_table = raa279972_of_table,
	},
	.probe = raa279972_probe,
	.remove = raa279972_remove,
	.id_table = raa279972_id,
};

module_i2c_driver(raa279972_driver);

MODULE_AUTHOR("Brian Kang <brian.kang.ry@renesas.com>");
MODULE_DESCRIPTION("RAA279972 AHL video decoder");
MODULE_LICENSE("GPL v2");
//=============================================================================
// END
//=============================================================================

