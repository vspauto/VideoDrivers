/*! \file raa279974.c
 *  \author Brian Kang
 *
 * Driver for Renesas RAA279974 Analog High-definition Link (AHL) receiver
 *
 * Copyright (C) 2020-2024 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 *
 * @code
 * Topology (do not use TAB)
 * ========
 *            +----+           +----+              +----+
 * 9971 -> (0)|    |  MIPITX   |    |->(1) => (0)->|VIN4| /dev/video0
 *            |    |(4) ==> (0)|CSI2|              +----+
 *            |    |  4Lane    |    |              +----+
 * 9971 -> (1)|    |           |    |->(2) => (0)->|VIN5| /dev/video1
 *            |    |           |    |              +----+
 *            |    |           |    |              +----+
 * 9971 -> (2)|9974|           |    |->(3) => (0)->|VIN6| /dev/video2
 *            |    |           |    |              +----+
 *            |    |           |    |              +----+
 * 9971 -> (3)|    |           |    |->(4) => (0)->|VIN7| /dev/video3
 *            |    |           +----+              +----+
 *            |    |           (CSI41 with VIN4~VIN7)
 * CVBS -> (5)|    |           (CSI40 with VIN0~VIN3)
 *            +----+
 * @endcode
 */
 
/*
Change History
240827 	RFC9[1:0]=00b,RFC7[7]=0.
		colorspace = V4L2_COLORSPACE_SMPTE170M;
*/ 
/*! \def DEBUG
 * enable debug message.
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
#include "raa279974-reg.h"

/**
 * for fool doxygen 
 */
#define STATIC static

/*!
 * \def SKIP_MULTI_FORMAT
 *
 * each channel can have a different format.
 * If you do not want MULTI_FORMAT, use SKIP_MULTI_FORMAT
 * With SKIP_MULTI_FORMAT, you can access only RAA279974_PORT_CSI2 port.
 * If you use MULTI_FORMAT, you must define SUPPORT_MULTI_FORMAT on rcar-csi2.c
 */
//#define SKIP_MULTI_FORMAT


/*!
 * \def SUPPORT_8842
 *
 * RAA278842 can send 1 CH output to 1080/720 Panel.
 * But its I2C to SoC, is disconnected on RAA279974 EVB.
 * If you manually connect RAA278842, and want to use,
 * enable below line, and add "panel=<1080|720>" on DTS.
 */
//#define SUPPORT_8842

/*!
 * \def SUPPORT_IMX8QXP
 *
 * IMX8QXP requests 4 source. (TBD).
 */
//#define SUPPORT_IMX8QXP

/*
 * Topology for iMX8QXP (Not not use TAB) \n
 * "mxc-mipi-csi.0" requires 4 inputs. \n
 * See mxc_md_create_links() on ./drivers/staging/media/imx/imx8-media-dev.c \n
 * And add "virtual-channel" for 4CH. \n
 *
 *       +-----+           +------+          +-----------+           +-------------------+               \n
 * -> (0)|     |(4) --> (0)|mxc-  |(4) -> (0)| mxc_isi.0 |(12) -> (0)| mxc_isi.0.capture |-> /dev/video1 \n
 * -> (1)|9974 |(6) --> (1)|mipi- |(5) -> (1)| mxc_csi.1 |(12)- > (0)| mxc_isi.1.capture |-> /dev/video2 \n
 * -> (2)|     |(7) --> (2)|csi.  |(6) -> (2)| mxc_csi.2 |(12) -> (0)| mxc_isi.2.capture |-> /dev/video3 \n
 * -> (3)|     |(8) --> (3)|0     |(7) -> (3)| mxc_csi.3 |(12) -> (0)| mxc_isi.3.capture |-> /dev/video4 \n
 *    (5)+-----+           +------+          | mxc_csi.4 |(12) -> (0)| mxc_isi.4.capture |-> /dev/video5 \n
 *                                           +-----------+           +-------------------+               \n
 
 * Pad6,Pad7,Pad8 is a dummy only for iMX8QXP link.
 */


/*!
 * \def bk_pr_err
 *
 * print error message\n
 * If you want to move to debug message, use bk_pr_errxx
 */
#define bk_pr_err(fmt,args...)		pr_err(fmt,##args)
#define bk_pr_errxx(fmt,args...)	pr_debug(fmt,##args)

/*!
 * \def bk_pr_debug
 *
 * print message \n
 * To see, use 'dmesg -c'
 */
#define bk_pr_debug(fmt,args...)	pr_debug(fmt,##args)
#define bk_pr_debugxx(fmt,args...)	pr_debug(fmt,##args)

/*!
 * \def bk_pr_info
 *
 * print information \n
 * it internally use pr_err()
 */
#define bk_pr_info(fmt,args...)		pr_err(fmt,##args)


/*!
 * \enum raa279974_ports
 * raa279974 ports		\n
 *  0~3 for individual AHL channel	(CH1~CH4)\n
 *  4 is for MIPITX		\n
 *  5 is for AFE(CVBS)	\n
 */
enum raa279974_ports {
	RAA279974_PORT0_AHL = 0,	/**< CH1 */
	RAA279974_PORT1_AHL = 1,	/**< CH2 */
	RAA279974_PORT2_AHL = 2,	/**< CH3 */
	RAA279974_PORT3_AHL = 3,	/**< CH4 */
	RAA279974_PORT_CSI2 = 4,	/**< output: MIPI_TX */
	RAA279974_PORT_AFE  = 5,	/**< CVBS on D0(or S0). R502[2:0] */
#ifdef SUPPORT_IMX8QXP
	RAA279974_PORT_CSI2_1 = 6, /* dummy source for iMX8qxp */
	RAA279974_PORT_CSI2_2 = 7, /* dummy source for iMX8qxp */
	RAA279974_PORT_CSI2_3 = 8, /* dummy source for iMX8qxp */
	RAA279974_PORT_MAX  = 9,
#else
	RAA279974_PORT_MAX  = 6,	/**< max port */
#endif
};
#define RAA279974_CSI2_SOURCE RAA279974_PORT_CSI2
#define RAA279974_CSI2_NR_PADS RAA279974_PORT_MAX


/*!
 * \struct raa279974_state
 */
struct raa279974_state {
	struct device *dev;
	struct i2c_client *client;
	struct mutex mutex;

	int is_dummy;
	atomic_t use_count;
	int debug;	/* en testpattern on vdloss */

	struct v4l2_subdev sd;
	struct fwnode_handle *sd_fwnode;	/* for root */
	struct media_pad pad;				/* for root */

	struct v4l2_ctrl_handler ctrl_hdl;

	struct device_node *endpoints[RAA279974_PORT_MAX];
	struct media_pad pads[RAA279974_CSI2_NR_PADS];

	int clock;	/* 0:def(non-continuous) 1:continuous 2:non-continuous */
	int vc;		/* MIPITX VirtualChannel, def(vc0,vc1,vc2,vc3) */
	int vc_swap;
	int lanes;	/* MIPITX lanes, def(4lane). 720P30_37M can support 2Lane. */
 
	int vid_source[4];	/**< 0:ISP 1:HDMI 2:AHD wo CCH */
	int vid_media[4];	/**< 0:DVP 1:BT656 2:MIPI */
	int vid_format[5];	/**< 0:720P30_37 1:720P60 2:1080P30 3:720P59 4:720P30_74*/
	int cch[4];			/**< 0:unknown(failed) 1:enabled 2:Disable(TBD)*/
	int panel;			/**< 0:disable, 720 or 1080 */
	
	int PseudoFrame;	/* 0 or 2,4 */
	struct v4l2_mbus_framefmt m_format[6];
	struct v4l2_subdev_frame_interval m_fi[6];
	struct v4l2_dv_timings m_timings[6];

	v4l2_std_id curr_norm;			/**< for AFE */
	int afe_field;

	struct v4l2_fract aspect_ratio;

	int input;  /**< 0~3:AHL channel 4:AHL broadcast 5:AFE */
	bool streaming;
	int turned_on_testpattern_on_ch0; //TBD
};
#define raa279974_sd_to_state(a) container_of(a, struct raa279974_state, sd)
#define raa279974_clinet_to_state(a) container_of(a, struct raa279974_state, client)
#define raa279974_ctrl_to_state(ctrl) container_of(ctrl->handler, struct raa279974_state, ctrl_hdl)


/* prototype */
static int raa279974_cch_check_WrStatus(struct raa279974_state *state,
	int chn, u16 remote_alias_id);
static int raa279974_set_pixelrate(struct v4l2_subdev *sd, s64 rate);

/*! 
 * \enum raa279974_cch_flags
 * controlchannel flags                      \n
 *  CCH_UNKNOWN  not initialized, or failed  \n
 *  CCH_ENABLED  Initialized. Good to use    \n
 *  CCH_DISABLED Disabled on DTS.            \n 
 */
enum raa279974_cch_flags {
	CCH_UNKNOWN = 0,	/**< unknown. (not initialized. or failed) */
	CCH_ENABLED = 1,	/**< initialized */
	CCH_DISABLED = 2,	/**< disabled */
};

/*! \enum raa279974_ahl_video_index
 *
 * VIDEO index for AHL.            \n
 * we are trying to support 0..4   \n
 */
enum raa279974_ahl_video_index {
	AHL_VIDEO_ID_1280X720P30_37M = 0,	/**< default. 720P30 */
	AHL_VIDEO_ID_1280X720P60     = 1,	/**< 720P60 */
	AHL_VIDEO_ID_1920X1080P30    = 2,	/**< 1080P30 */
	AHL_VIDEO_ID_1280X720P59_94  = 3,	/**< 720P59.94 */
	AHL_VIDEO_ID_1280X720P30_74M = 4,	/**< 720P30 with 74MHz */
	AHL_VIDEO_ID_720X480I60      = 5,	/**< for NTSC. Do not use */
	AHL_VIDEO_ID_720X576I50      = 6,	/**< for PAL. Do not use */
	AHL_VIDEO_ID_1280X720P15_18M = 7,	/**< for FPGA. Do not use */
	AHL_VIDEO_ID_640X480P60      = 8,   /**< Do not use */ 
	AHL_VIDEO_ID_MAX             = 9,   /**< max index value */
};

/*!
 * \struct raa279974_ahl_video_standards
 */
struct raa279974_ahl_video_standards {
	struct v4l2_dv_timings timings;
	u8 vid_std;
	u32 numerator;
	u32 denominator;
};

static const struct raa279974_ahl_video_standards raa279974_ahl_video_standards[] = {
	{ V4L2_DV_BT_CEA_1280X720P30_37M,	63,100,3000 },	//0:720P30_37M
	{ V4L2_DV_BT_CEA_1280X720P60,		4, 100,6000 },	//1:1280x720
	{ V4L2_DV_BT_CEA_1920X1080P30,		34,100,3000 },	//2:1080P30
	{ V4L2_DV_BT_CEA_1280X720P59_94,	4, 100,5994 },	//3:1280x720 59.94Hz
	{ V4L2_DV_BT_CEA_1280X720P30,		62,100,3000 },	//4:720P30_74M

	{ V4L2_DV_BT_CEA_720X480I59_94,		6, 100,6000 },	//5:480I for NTSC
	{ V4L2_DV_BT_CEA_720X576I50,		21,100,5000 },	//6:576I for PAL
	{ V4L2_DV_BT_CEA_1280X720P15_18M,	64,100,1500 },	//7:720P15_18M
	{ V4L2_DV_BT_CEA_640X480P59_94,		1, 100,6000 },	//8:640x480--Not Support
};

/*!
 * \struct raa279974_video_standards
 */
struct raa279974_video_standards {
	char desc[32];
	u8 vid_std;
	u8 mipi_lane;
	struct v4l2_dv_timings timings;
	u32 numerator;
	u32 denominator; 
	__u32 pixelformat;
	int vid_format;
};

static const struct raa279974_video_standards raa279974_prim_mode_cea[] = {
	{ "720P30_37M 4", 0x3E, 4,
		V4L2_DV_BT_CEA_1280X720P30_37M,   1,30, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1280X720P30_37M
	},
	{ "720P30_37M 2", 0x3E, 2,
		V4L2_DV_BT_CEA_1280X720P30_37M,   1,30, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1280X720P30_37M
	}, 

	{ "720P60 4", 0x04, 4,
		V4L2_DV_BT_CEA_1280X720P60,   1,60, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1280X720P60
	},

	{ "1080P30 4", 34, 4,
		V4L2_DV_BT_CEA_1920X1080P30,  1,30, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1920X1080P30
	},

	{ "720P59.94 4", 0x04, 4,
		V4L2_DV_BT_CEA_1280X720P59_94,  100,5994, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1280X720P59_94
	},

	{ "720P30_74M 4", 0x3E, 4,
		V4L2_DV_BT_CEA_1280X720P30,   1,30, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1280X720P30_74M
	},

	{ "480I 1", 0x06, 1, /* TBD. for NTSC */ 
		V4L2_DV_BT_CEA_720X480I59_94, 1,60, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_720X480I60
	},

	{ "576I 1", 21, 1, /* TBD. for PAL */ 
		V4L2_DV_BT_CEA_720X576I50, 1,50, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_720X576I50
	},

	{ "720P15_18M 4", 0x64, 4, /* TBD for FPGA */
		V4L2_DV_BT_CEA_1280X720P15_18M,   1,15, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_1280X720P15_18M
	},

	{ "auto", 0x01, 1, /* TBD */
		V4L2_DV_BT_CEA_640X480P59_94, 1,60, V4L2_PIX_FMT_UYVY,
		AHL_VIDEO_ID_640X480P60
	},

	{} /* last */
};


/*!
 * \def __v4l2_fmt(f)
 * to print four character (FourCC) codes
 * use pr_err("%c%c%c%c", __v4l2_fmt(pixelformat))
 */
#define __v4l2_fmt(f) \
	((f) >>  0) & 0xFF, \
	((f) >>  8) & 0xFF, \
	((f) >> 16) & 0xFF, \
	((f) >> 24) & 0xFF

/*! \brief convert code to string.
 *
 * convert code to string.              \n
 * For UYVY8_2X8 or UYVY8_1X16.         \n
 *	MEDIA_BUS_FMT_UYVY8_2X8		0x2006  \n
 *	MEDIA_BUS_FMT_UYVY8_1X16	0x200f  \n
 *	MEDIA_BUS_FMT_YUYV8_1X16)	0x2011  \n
 *	MEDIA_BUS_FMT_BGR888_1X24)	0x1013  \n
 *	MEDIA_BUS_FMT_RGB888_1X24)	0x100a  \n
 *	MEDIA_BUS_FMT_YUYV8_2X8) 	0x2008  \n
 * @param p		it does not check size. provide enough buffer.
 */
STATIC void code_to_str(u32 code, char *p)
{
	if(code==MEDIA_BUS_FMT_UYVY8_2X8)   { strcpy(p, "UYVY8_2X8");   return; }	/* 0x2006 */
	if(code==MEDIA_BUS_FMT_UYVY8_1X16)  { strcpy(p, "UYVY8_1X16");  return; }	/* 0x200f */
	if(code==MEDIA_BUS_FMT_YUYV8_1X16)  { strcpy(p, "YUYV8_1X16");  return; }	/* 0x2011 */
	if(code==MEDIA_BUS_FMT_BGR888_1X24) { strcpy(p, "BGR888_1X24"); return; }	/* 0x1013 */
	if(code==MEDIA_BUS_FMT_RGB888_1X24) { strcpy(p, "RGB888_1X24"); return; }	/* 0x100a */
	if(code==MEDIA_BUS_FMT_YUYV8_2X8)   { strcpy(p, "YUYV8_2X8");   return; }	/* 0x2008 */
	sprintf(p, "unknown:0x%04x", code);
}

/*! \brief convert code to pixelformat.
 *
 * convert code to pixelformat            \n
 * driver supports only V4L2_PIX_FMT_UYVY
 */
STATIC u32 code2pixelformat(u32 code)
{
	if(code == MEDIA_BUS_FMT_RGB888_1X24)
		return V4L2_PIX_FMT_BGR24;

	return V4L2_PIX_FMT_UYVY;
}

/*! \brief convert field to string.
 *
 * @param p		it does not check size. provide enough buffer.
 * @return
 *	0: it includes ":number"        \n
 *  else: return field value again. For P and I  \n
 */
STATIC int field_to_str(u32 field, char *p)
{
	switch(field) {
	case V4L2_FIELD_ANY:           strcpy(p,"ANY:0"); break;
	case V4L2_FIELD_NONE:          strcpy(p,"P"); return V4L2_FIELD_NONE;
	case V4L2_FIELD_INTERLACED:    strcpy(p,"I"); return V4L2_FIELD_INTERLACED;
	case V4L2_FIELD_ALTERNATE:     strcpy(p,"ALTERNATE:7"); break;
	case V4L2_FIELD_INTERLACED_TB: strcpy(p,"INTERLACED_TB:8"); break;
	case V4L2_FIELD_INTERLACED_BT: strcpy(p,"INTERLACED_BT:9"); break;
	default:                       sprintf(p," unknown:%d",field); break;
	}
	return 0;
}

/*!
 * \brief convert interval to string.
 *
 * numerator need 100 for internal format  \n
 * return 30, 60 or 59.94.                 \n
 * @param p		it does not check size. provide enough buffer.
 */
STATIC void interval_to_str(struct v4l2_subdev_frame_interval *p_fi, char *p)
{
	u32 int_value, decimal_point_value;
	
	if(p_fi->interval.numerator != 100) {
		strcpy(p, "wrong numerator");
		return;
	}
	int_value= p_fi->interval.denominator / 100;
	decimal_point_value = p_fi->interval.denominator % 100;
	if(decimal_point_value == 0)
		sprintf(p, "%d", int_value);
	else
		sprintf(p, "%d.%02d", int_value, decimal_point_value);
	return;
}

/*!
 * \brief check double_clk.
 *
 * Is it use a double clock ?                        \n
 * (state->vid_media == 2) uses 16bit bus.           \n
 * others are using 8bit bus and need a double clock.\n
 * @param chn
 * @return 0:16bit bus, 1:8bit bus that uses a double clock for UYVY.
 */
STATIC int is_double_clk(struct raa279974_state *state, int chn)
{
	if(state->vid_source[chn] == 1 && state->vid_media[chn] == 2)
		/* UYVY(16bpp) on 16bit bus */
		return 0; /* UYVY(16bpp) on 16bit bus */

	/* UYVY(16bpp) on 8bit bus */
	/* Yes, it is a double clock */
	return 1; 
}

/*!
 * \brief get the max channel number.
 *
 * we do not support 3 and 0.
 * @return
 *    1: if state->vc == 0x01     \n
 *    2: if state->vc == 0x03     \n
 *    4: assume state->vc == 0x0F \n
 */
STATIC int get_max_channels(struct raa279974_state *state)
{
	if(state->vc == 0x01)
		return 1;
	if(state->vc == 0x03)
		return 2;
		
	return 4; /* default */
}

/*!
 * \brief check multi_format.
 *
 * is multi format ?
 * @return
 *   1: Yes, it is the multi-format.      \n
 *   0: No, all channel have same format.
 */
STATIC int is_multi_format(struct raa279974_state *state)
{
	int chn;
	int max_chn = get_max_channels(state);

	for(chn=1; chn < max_chn; chn++) {
		if(state->vid_format[0] != state->vid_format[chn])
			return 1;
	}
	return 0;
}

/*!
 * \brief get expected picture_height.
 *
 * return the expected pic_height 
 * @param chn
 * @return
 *		480 or 576 on CVBS. \n
 *		720 or 1080P on ALH.
 */
STATIC int expected_picture_height(struct raa279974_state *state, int chn)
{
	if(state->input == RAA279974_PORT_AFE) {
		if(state->curr_norm & V4L2_STD_525_60)  /* or V4L2_STD_625_50 */
			return 480; /* NTSC */
		return 576; /* PAL */
	}

	if(state->vid_format[chn] == 2)
		return 1080;
	return 720;
}

/*!
 * \brief print mbus format.
 *
 * print width x height [P|I] interval code [AHL|CVBS] {Pad#} nCH+nLane \n
 * driver support UYVY8_2X8 or UYVY8_1X16.                              \n
 *                                                  \n
 * output example                                   \n
 * caller 1280x720P30 UYVY8_2X8 AHL 4CH+4Lane       \n
 * caller 1280x720P30 UYVY8_2X8 AHL Pad0 4CH+4Lane  \n
 * caller 720x480P60 UYVY8_2X8 CVBS 1CH+1Lane       \n
 *                                                  \n
 * @param func
 * @param chn
 */
STATIC void print_fmt_input_mbus(
	struct raa279974_state *state,
	const char *func, int chn)
{
	struct v4l2_mbus_framefmt *p_format;
	struct v4l2_subdev_frame_interval *p_fi;
	char strings[128];
	char temp[30];
	int ret;

	p_format = &state->m_format[chn];
	p_fi = &state->m_fi[chn];

	strcpy(strings, func);

	/* resolution */
	if(state->PseudoFrame)
		sprintf(temp,"%dx%d", p_format->width+4, p_format->height * state->PseudoFrame);
	else
		sprintf(temp,"%dx%d", p_format->width, p_format->height);
	strcat(strings, " ");
	strcat(strings, temp);

	/* field */
	ret = field_to_str(p_format->field, temp);
	if(ret==0)
		strcat(strings, " ");
	strcat(strings, temp);
	if(ret==0)
		strcat(strings, " ");

	/* interval */
	interval_to_str(p_fi, temp);
	strcat(strings, temp);

	/* code */
	code_to_str(p_format->code, temp);
	strcat(strings, " ");
	strcat(strings, temp);

	/* CVBS/AHL [input pad] */
	strcat(strings, " ");
	if(state->input == RAA279974_PORT_AFE) {
		strcat(strings, "CVBS ");
	}
	else {
		strcat(strings, "AHL ");
		if(state->input != RAA279974_PORT_CSI2) {
			sprintf(temp, "Pad%d ", state->input);
			strcat(strings, temp);
		}
	}
	/* nCH+nLane */
	sprintf(temp, "%dCH+%dLane", get_max_channels(state), state->lanes);
	strcat(strings, temp);
	strcat(strings, "\n");

	bk_pr_debug("%s",strings);
}

/*!
 * \brief print 'invalid input'.
 *
 * print 'invalid input' if V4L2 command is invalid on current state->input.
 */
STATIC void print_invalid_cmd_on_current_input(struct raa279974_state *state, const char *func)
{
	if(state->input == RAA279974_PORT_AFE) {
		bk_pr_debug("Invalid AFE cmd on %s\n",func);
		bk_pr_debug("  execute v4l2-ctl -d /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'\n");
	}
	else {
		bk_pr_debug("Invalid AHL cmd on %s\n",func);
		bk_pr_debug("  execute v4l2-ctl -d /dev/v4l-subdev1 --s-routing '4 -> 4 [1]'\n");
	}
}

/*!
 * \brief convert interval to internal format.
 *
 * internal format use 100 numerator.      \n
 * convert FPS to the interval format      \n
 *	1001/30000 = 29.97002997 => 100/2997   \n 
 *	1001/60000 = 59.94005994 => 100/5994   \n
 *
 * @param [in] fi
 * @param [out] numerator. fixed 100.
 * @param [out] denominator
 */
STATIC void raa279974_convert_interval_100(
	struct v4l2_subdev_frame_interval *fi,
	u32 *numerator, u32 *denominator)
{
	u64 temp64; /**< max 60000*100=0x5B8D80 */

	temp64 = fi->interval.denominator;
	temp64 *= 100; 
	temp64 /= fi->interval.numerator;
	*denominator = (u32)temp64;
	*numerator = 100;
}

#define RAA279974_AHL_MIN_WIDTH			720
#define RAA279974_AHL_MIN_HEIGHT		480
#define RAA279974_AHL_MAX_WIDTH			1920
#define RAA279974_AHL_MAX_HEIGHT		1080
#define RAA279974_AHL_MIN_PIXELCLOCK	13500000
#define RAA279974_AHL_MAX_PIXELCLOCK	74250000

STATIC const struct v4l2_dv_timings_cap raa279974_ahl_timings_cap = {
	.type = V4L2_DV_BT_656_1120,
	/* keep this initialization for compatibility with GCC < 4.4.6 */
	.reserved = { 0 },

	V4L2_INIT_BT_TIMINGS(RAA279974_AHL_MIN_WIDTH, RAA279974_AHL_MAX_WIDTH,
		RAA279974_AHL_MIN_HEIGHT, RAA279974_AHL_MAX_HEIGHT,
		RAA279974_AHL_MIN_PIXELCLOCK, RAA279974_AHL_MAX_PIXELCLOCK,
		V4L2_DV_BT_STD_CEA861 | V4L2_DV_BT_STD_DMT, V4L2_DV_BT_CAP_PROGRESSIVE)
};

/*!
 * \brief print video format.
 *
 * @param chn
 * @param func
 */
STATIC void print_video_format(struct raa279974_state *state, int chn, const char *func)
{
	struct v4l2_mbus_framefmt *p_format;
	p_format = &state->m_format[chn];

	bk_pr_debug("%s ch%d vid_format:%d %dx%d%s %d/%d %lldHz \n",
		func, chn, 
		state->vid_format[chn],
		p_format->width, p_format->height,
		p_format->field == V4L2_FIELD_NONE ? "P":"I",
		state->m_fi[chn].interval.numerator, state->m_fi[chn].interval.denominator,
		state->m_timings[chn].bt.pixelclock);
}

/**
 * update                 \n
 *  state->m_timings[chn] \n
 *  state->m_fi[chn]      \n
 *  state->m_format[chn].width  \n
 *  state->m_format[chn].height  \n
 * from state->vid_format[chn] \n
 *
 * @param chn
 * @note It does not update state->m_format[chn].code. \n
 *        caller have to update after this function.
 */
STATIC int set_timings_fi_format(struct raa279974_state *state, int chn)
{
	int index = state->vid_format[chn];
	
	if(index >= AHL_VIDEO_ID_MAX) {
		bk_pr_err("%s ch%d Invalid format:%d\n",__func__, chn, state->vid_format[chn]);
		return 1;
	}

	state->m_timings[chn] = raa279974_ahl_video_standards[index].timings;
	state->m_fi[chn].interval.numerator = raa279974_ahl_video_standards[index].numerator;
	state->m_fi[chn].interval.denominator = raa279974_ahl_video_standards[index].denominator;
	state->m_format[chn].width = state->m_timings[chn].bt.width;
	state->m_format[chn].height = state->m_timings[chn].bt.height;

	return 0;
}

/**
 * \brief check vin.xxx[] combination
 *
 * check combination for vid_source[], vid_media[],vid_format[].
 *
 * @return
 *   0:OK                 \n
 *   else:something wrong \n
 */
STATIC int raa289974_check_vid_combination(struct raa279974_state *state)
{
	int chn;
	
	for(chn=0; chn < 4; chn++) {

		if(state->vid_source[chn] > 2) {
			bk_pr_err("%s Err ch%d vid_source:%d\n", 
				__func__, chn, state->vid_source[chn]);
			return 1;
		}
		if(state->vid_media[chn] > 2) {
			bk_pr_err("%s Err ch%d vid_media:%d\n", 
				__func__, chn, state->vid_media[chn]);
			return 2;
		}
		if(state->vid_format[chn] > 4) {
			bk_pr_err("%s Err ch%d vid_format:%d\n", 
				__func__, chn, state->vid_format[chn]);
			return 3;
		}

		if(state->vid_source[chn] == 0
		|| state->vid_source[chn] == 2) {
			if(state->vid_format[chn] != 0) {
				bk_pr_err("%s Err ch%d vid_source:%d need vid_format:%d\n", 
					__func__, chn, 
					state->vid_source[chn], 0);
				return 4;
			}
		}
		else if(state->vid_source[chn] == 1) {
			if(state->vid_media[chn] == 0) {
				bk_pr_err("%s Err ch%d vid_source:%d cannot support vid_media:%d\n", 
					__func__, chn, 
					state->vid_source[chn], state->vid_media[chn]);
				return 5;
			}
		}
	}
	return 0;
}

/**
 * check vs_swap validation
 *
 * all 4CH cannot be duplicated
 * @return
 *	0:OK 1:invalid
 *
 * @see R674
 */
STATIC int raa279974_check_vc_swap_combination(struct raa279974_state *state)
{
	int chn, i;
	int found;
	u8 temp;

	for(chn=0; chn < 4; chn++) { //00 01 10 11
		found = 0;
		for(i=0; i < 4; i++) {
			temp = state->vc_swap;
			temp >>= i*2;
			temp &= 0x03;
			if(chn == temp) {
				found = 1;
				break;
			}
		}
		if(found == 0) {
			bk_pr_err("%s Err vs_swap:%02x\n", __func__, state->vc_swap);
			bk_pr_err("%s Err vs_swap:%02x\n", __func__, state->vc_swap);
			return 1; //failed
		}
	}
	return 0; //successed
}


/*
 *===========================================================================
 * HW Interface
 *
 *	WriteI2C, ReadI2C,
 *	WriteClientI2C, ReadClientI2C,..
 *	WriteCC, ReadCC,..
 *===========================================================================
 */

/*
 * I2C read & write -------------------------------------------------
 *
 *        min    Max                                Timeout
 *        ---    ---                                -------
 * I2C    none  100k(STD),400k(Fast) 2M(HighSpeed)  none
 * SMBus  10kHz 100kHz                              35ms
 *
 * @see I2C speed is &i2c4 { ..clock-frequency = <400000>; ..} on DTS.
 */

//-------------------------------------------------------------------
// I2C command for Host itself
//-------------------------------------------------------------------

/**
 * I2C Write command for Host(RAA279974) itself.
 *
 * @param client
 * @param reg
 *        reg index.(8bit)
 * @param value
 *        data that will be written(8bit)
 * @return
 *	0:success
 *  others: negative errno or -EIO.
 */
STATIC int WriteI2C(struct i2c_client *client, u8 reg, u8 value)
{
	u8 data[2] = { reg, value };
	int ret;

	ret = i2c_master_send(client, data, 2);
	if(ret == 2)
		return 0;
	bk_pr_errxx("%s Err i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);

	return ret < 0 ? ret : -EIO; /* return i2c error no */
}

/**
 * WriteI2C with U16 data
 *
 * @param client
 * @param reg
 *        reg index.(8bit)
 * @param value
 *        data that will be written(16bit)
 * @return
 *	0:success
 *  others: negative errno or -EIO.
 */
STATIC int WriteI2CW(struct i2c_client *client, u8 reg, u16 value)
{
	u8 data[3];
	int ret;

	data[0] = reg;
	data[1] = value >> 8;
	data[2] = value;
	
	ret = i2c_master_send(client, data, 3);
	if(ret == 3)
		return 0;

	bk_pr_errxx("%s Err i2c send [%x]=%x ret:%d\n", __func__, reg, value, ret);

	return ret < 0 ? ret : -EIO; /* return i2c error no */
}

/**
 * download reg_value table
 *
 * @param client
 * @param *reg_value
 *        struct reg_value array. \n
 *        {reg, value} format.
 * @param size
 *        number of reg_value items
 */
STATIC int WriteI2CS(struct i2c_client *client, struct reg_value *config, int size)
{
	int i;
	int ret;

	for(i=0; i < size; i++) {
		ret = WriteI2C(client, config[i].reg, config[i].value);
		if(ret)
			return ret;
	}
	return 0;
}

/**
 * download array table
 *
 * @param array
 *	first pair is "I2C_ID_9974, 0".         \n
 *	repeat  "reg, value", "reg, value",...  \n
 *	last pair is "0xFF,0xFF".               \n
 * @param fReplacePageF
 *	if (fReplacePageF)                                     \n
 *		replace the page number from 0xF to fReplacePageF. \n
 * @note if reg is 0xFF, value is for the Page. 
 * @return
 *	0:success                                          \n
 *	1:failed. Null array, Not starts from I2C_ID_9974  \n
 *	others: negative errno or -EIO.
 */
STATIC int WriteI2C_array(struct raa279974_state *state, const u8 *array, int fReplacePageF)
{
	struct i2c_client *client = state->client;
	const u8 *p = array;
	u8 data[2];
	int ret;

	if(state->is_dummy)
		return 0;

	if(p == NULL) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	data[0] = *p++;
	data[1] = *p++;
	if(data[0] != I2C_ID_9974 || data[1] != 0) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	while(1) {
		if(p == NULL)
			break;

		data[0] = *p++; /* register # */
		data[1] = *p++; /* value */

		if(data[0]==0xFF && data[1]==0xFF)
			break;

		/* replace page if (value==0x0F) and (fReplacePageF != 0) */
		if(data[0]==0xFF && fReplacePageF && data[1]==0x0F)
			data[1] = fReplacePageF;

		ret = i2c_master_send(client, data, 2);
		if (ret < 2) {
			bk_pr_errxx("%s Err i2c send [%x]=%x ret:%d\n", 
				__func__, data[0], data[1], ret);
			return ret < 0 ? ret : -EIO; /* return i2c error no */
		}
	}
	return 0;
}

/**
 * I2C Read command for Host(RAA279974) itself.
 *
 * @param client
 * @param reg
 *	reg index. (8bit)
 * @param *val
 *	data pointer that will be read(8bit)
 * @return
 *	0: success                      \n
 *	others: negative error or -EIO
 */
STATIC int ReadI2C(struct i2c_client *client, u8 reg, volatile u8 *val)
{
	u8 data[1] = { reg };
	int ret;

	ret = i2c_master_send(client, data, 1);
	if (ret < 1) {
		bk_pr_errxx("%s Err i2c send [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
	}
	ret = i2c_master_recv(client, (u8 *)val, 1);
	if (ret < 1) {
		bk_pr_errxx("%s Err i2c recv [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */
	}
	return 0;
}

/**
 * ReadI2C with U16 data
 * @param client
 * @param reg
 *        reg index.(8bit)
 * @param value
 *        data pointer that will be read(16bit)
 * @return
 *	0:success
 *  others: negative errno or -EIO.
 */
STATIC int ReadI2CW(struct i2c_client *client, u8 reg, u16 *val)
{
	unsigned char data[2] = { reg };
	int ret;

	ret = i2c_master_send(client, data, 1);
	if (ret < 1) {
		bk_pr_errxx("%s Err i2c send [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */  
	}
	ret = i2c_master_recv(client, data, 2);
	if (ret < 2) {
		bk_pr_errxx("%s Err i2c recv [%x] ret:%d\n", __func__, reg, ret);
		return ret < 0 ? ret : -EIO; /* return i2c error no */  
	}
	*val = data[0];
	*val <<= 8;
	*val |= data[1];
	return 0;
}


//-------------------------------------------------------------------
// I2C command for a different I2C ID.
//-------------------------------------------------------------------

/**
 * I2C Write command that use a different I2C ID.
 * Normally for TW8842 Panel (and CCH).
 *
 * @param client
 * @param i2c_addr  7bit index for Client I2C ID
 * @param data
 * @param _nW   number of write bytes(include index and data).
 * @return
 *	0:success         \n
 *  1: _nW was 0 or 1.(too small)
 *  others: negative errno or -EIO.
 */
STATIC inline int _WriteClientI2C(struct i2c_client *client, 
	u16 i2c_addr, u8 *data, u8 _nW)
{
	u16 saved_addr;
	int ret;

	saved_addr = client->addr;
	client->addr = i2c_addr;

	if(_nW < 2) {
		bk_pr_err("%s Invalid _nW:%d\n",__func__, _nW);
		client->addr = saved_addr;
		return 1;
	}

	ret = i2c_master_send(client, data, _nW);
	if(ret == _nW) {
		client->addr = saved_addr;
		return 0;
	}

	bk_pr_errxx("%s Err i2c send (%x) %02X:%02X... %d->%d\n",
		__func__, i2c_addr << 1, data[0],data[1],  _nW, ret);

	client->addr = saved_addr;
	return ret < 0 ? ret : -EIO;
}

/**
 * I2C Write command for client.
 *
 * @param client
 * @param i2c_addr
 *        I2C ID for client device.
 * @param idx
 *        reg index.(8bit)
 * @param value
 *        data that will be written(8bit)
 * @return
 *	0:success
 *  others: negative errno or -EIO.
 */

STATIC int WriteClientI2C(struct i2c_client *client, u16 i2c_addr, u8 idx, u8 value)
{
	u8 data[2] = { idx, value };
	int ret;

	ret = _WriteClientI2C(client, i2c_addr, data, 2);
	return ret;
}

#if 0
STATIC int WriteClientI2CW(struct i2c_client *client, u16 i2c_addr, u8 idx, u16 value)
{
	u8 data[3];
	int ret;

	data[0] = idx;
	data[1] = value >> 8;
	data[2] = value;
	ret = _WriteClientI2C(client, i2c_addr, data, 3);
	return ret;
}
#endif

#if 0 
/**
 * download array table
 *
 * first pair is "I2C_ID, 0".
 * repeat  "reg, value", "reg, value",...
 * last pair is "0xFF,0xFF".
 */
STATIC int WriteClientI2C_array(struct i2c_client *client, const u8 *array)
{
	const u8 *p = array;
	u16 i2c_addr;
	u8 data[2];
	int ret;

	if(p == NULL) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	i2c_addr = *p++;
	data[1]  = *p++;
	if(data[1]) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}
	while(1) {
		if(p == NULL)
			break;

		data[0] = *p++;
		data[1] = *p++;
		if(data[0] == 0xFF && data[1] == 0xFF)
			break;

		ret = _WriteClientI2C(client, i2c_addr, data, 2);
		if(ret) {
			bk_pr_errxx("%s Err (%x) [%x]=%x\n",__func__, i2c_addr << 1, data[0],data[1]); 
			return ret;
		}
	}
	return 0;
}
#endif

/**
 * I2C Read command that use a different I2C ID.
 *
 * Normally for TW8842 Panel (and CCH).
 *
 * @param client
 * @param i2c_addr  7bit index
 * @param idx
 * @param _nW   number of index bytes(1 for 8bit index, 2 for 16bit index).
 * @param data
 * @param _nW   number of read bytes(1,2, or 4).
 * @return
 *  0:success         \n
 *  others: negative errno or -EIO.

 */
STATIC inline int _ReadClientI2C(struct i2c_client *client, 
	u16 i2c_addr, u8 *idx, u8 _nW,  u8 *data, u8 _nR)
{
	u16 saved_addr;
	int ret;

	saved_addr = client->addr;
	client->addr = i2c_addr;

	ret = i2c_master_send(client, idx, _nW);
	if (ret < _nW) {
		bk_pr_errxx("%s Err i2c send (%x) %02X %d->%d\n", 
			__func__, i2c_addr << 1, data[0], _nW, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
	}
	ret = i2c_master_recv(client, data, _nR);
	if (ret < _nR) {
		bk_pr_errxx("%s Err i2c recv (%x) %02X %d->%d\n", 
			__func__, i2c_addr << 1, data[0], _nR, ret);
		client->addr = saved_addr;
		return ret < 0 ? ret : -EIO;
	}

	client->addr = saved_addr;
	return 0;
}

/**
 * I2C Read command for client
 *
 * @param client
 * @param i2c_addr
 *        I2C ID for client device.
 * @param idx
 *        reg index.(8bit)
 * @param value
 *        data that will be written(8bit)
 * @return
 *	0:success
 *  others: negative errno or -EIO.
 */
STATIC int ReadClientI2C(struct i2c_client *client, u16 i2c_addr, u8 idx, u8 *value)
{
	int ret;

	ret = _ReadClientI2C(client, i2c_addr, &idx,1, value,1);
	return ret;
}

#if 0
STATIC int ReadClientI2CW(struct i2c_client *client, u16 i2c_addr, u8 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadClientI2C(client, i2c_addr, &idx,1, data,2);

	*value = data[0];
	*value <<= 8;
	*value |= data[1];

	return ret;
}
#endif


//-------------------------------------------------------------------
// I2C command for CCH(ControlChannel)
//-------------------------------------------------------------------

/*! \def CC_RETRY
 *  CCH retry number.
*/
#define CC_RETRY	10


/**
 * Write Command for ControlChannel.
 *
 * @param state
 * @param chn
 * @param remote_alias_id
 * @param idx
 * @param value
 * @return
 *	0:success                       \n
 *  others: negative errno or -EIO.
 *
 * @note Write Command                                             \n
 * ------------                                                    \n
 *  use ALIAS_ID.                                                  \n
 *  max 8 bytes include the index.                                 \n
 * @code
 *  step1. _WriteClientI2C().
 *  step2. raa279974_cch_check_WrStatus().
 *	  step2.1 wait if vblank flag was on.
 *	  step2.2 read the write status register.(R430)
 *	  step2.3 check the Write Done flag on IRQ register(R011[0]).
 *			  If fail, clear IRQ flag.
 *	  step2.4 check the write status register.
 *  step3. If fail, retry step1, step2.
 * @endcode
 */
STATIC int WriteCC(struct raa279974_state *state, int chn,
	u16 remote_alias_id, u8 idx, u8 value)
{
	struct i2c_client *client = state->client;
	u8 data[2] = { idx, value };
	int retry;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteClientI2C(client, remote_alias_id+chn, data, 2);
		if(ret) {
			bk_pr_debug("%s Warn _WriteClientI2C (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		ret = raa279974_cch_check_WrStatus(state, chn, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_errxx("%s Err (%02X) [%x]=%x\n",__func__, (remote_alias_id+chn), idx, value);
	return ret;
}

#if 0
STATIC int WriteCCW(struct raa279974_state *state, int chn, u16 remote_alias_id, u8 idx, u16 value)
{
	struct i2c_client *client = state->client;
	u8 data[3];
	int retry;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	data[0] = idx;
	data[1] = value >> 8;
	data[2] = value;
	
	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteClientI2C(client, remote_alias_id+chn, data, 3);
		if(ret) {
			bk_pr_debug("%s Warn _WriteClientI2C (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		ret = raa279974_cch_check_WrStatus(state, chn, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_errxx("%s Err (%02X) [%x]=%x\n",__func__, (remote_alias_id+chn), idx, value);

	return ret;
}
#endif

/**
 * WriteCC Command for 2byte index + 1byte data on LittleEndian.
 */
STATIC int WriteCC_21LE(struct raa279974_state *state, int chn,
	u16 remote_alias_id, u16 idx, u8 value)
{
	struct i2c_client *client = state->client;
	u8 data[3];
	int retry;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	data[0] = idx >> 8;
	data[1] = idx;
	data[2] = value;
	
	for(retry = 0; retry < CC_RETRY ; retry++) {
		ret = _WriteClientI2C(client, remote_alias_id+chn, data, 3);
		if(ret) {
			bk_pr_debug("%s Warn _WriteClientI2C (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		ret = raa279974_cch_check_WrStatus(state, chn, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		break;
	} 
	if(retry == CC_RETRY)
		bk_pr_errxx("%s Err (%02X) [%x]=%x\n",__func__, (remote_alias_id+chn), idx, value);

	return ret;
}

/**
 * WriteCC Command for 2byte index + 2byte data on LittleEndian.
 */
STATIC int WriteCC_22LE(struct raa279974_state *state, int chn,
	u16 remote_alias_id, u16 idx, u16 value)
{
	struct i2c_client *client = state->client;
	u8 data[4];
	int retry;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	data[0] = idx >> 8;
	data[1] = idx;
	data[2] = value >> 8;
	data[3] = value;

	for(retry = 0; retry < CC_RETRY ; retry++) {	
		ret = _WriteClientI2C(client, remote_alias_id+chn, data, 4);
		if(ret) {
			bk_pr_debug("%s Warn _WriteClientI2C (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		ret = raa279974_cch_check_WrStatus(state, chn, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		break;
	}
	if(retry == CC_RETRY)
		bk_pr_errxx("%s Err (%02X) [%x]=%x\n",__func__, (remote_alias_id+chn), idx, value);

	return ret;
}

/**
 * WriteCC Command for 2byte index + 4byte data on LittleEndian.
 */
STATIC int WriteCC_24LE(struct raa279974_state *state, int chn,
	u16 remote_alias_id, u16 idx, u32 value)
{
	struct i2c_client *client = state->client;
	u8 data[6];  
	int retry;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	data[0] = idx >> 8;
	data[1] = idx;
	data[2] = value >> 24;
	data[3] = value >> 16;
	data[4] = value >> 8;
	data[5] = value;

	for(retry = 0; retry < CC_RETRY ; retry++) {  
		ret = _WriteClientI2C(client, remote_alias_id+chn, data, 6);
		if(ret) {
			bk_pr_debug("%s Warn _WriteClientI2C (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		ret = raa279974_cch_check_WrStatus(state, chn, remote_alias_id);
		if(ret) {
			bk_pr_debug("%s Warn status (%02X) retry:%d\n",
				__func__, (remote_alias_id+chn), retry);
			continue;
		}
		break;
	} 
	if(retry == CC_RETRY)
		bk_pr_errxx("%s Err (%02X) [%x]=%x\n",__func__, (remote_alias_id+chn), idx, value);

	return ret;
}

/**
 * download array table with WriteCC Command.
 */
STATIC int WriteCC_array(struct raa279974_state *state, int chn, const u8 *array)
{
	const u8 *p = array;
	u16 remote_alias_id;
	u8 idx, data;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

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

		ret = WriteCC(state, chn, remote_alias_id, idx, data);
		if(ret) {
			bk_pr_errxx("%s Err (%02x) [%02x]=%02x\n",
				__func__, (remote_alias_id+chn), idx,data);
			return ret;
		}
	}
	return 0;
}

/**
 * download array table that has multi mode
 *
 * if mode==22, use WriteCC_22LE  \n
 * if mode==24, use WriteCC_24LE  \n
 * default, use WriteCC Command.
 */
STATIC int WriteCC_multi_array(struct raa279974_state *state, int chn,
	const struct multi_i2c_array_str *array)
{
	const struct multi_i2c_array_str *p = array;
	u16 remote_alias_id;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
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
			ret = WriteCC_22LE(state, chn, remote_alias_id, 
					p->idx, (u16)p->value);
			if(ret)
				bk_pr_errxx("%s Err (%02x) [%04x]=%04x\n",
					__func__, (remote_alias_id+chn), p->idx, (u16)p->value);
		}
		else if(p->mode==24) {
			ret = WriteCC_24LE(state, chn, remote_alias_id, 
					p->idx, p->value);
			if(ret)
				bk_pr_errxx("%s Err (%02x) [%04x]=%08lx\n",
					__func__, (remote_alias_id+chn), p->idx, p->value);
		}
		else {
			ret = WriteCC(state, chn, remote_alias_id, 
					(u8)p->idx, (u8)p->value);
			if(ret)
				bk_pr_errxx("%s Err (%02x) [%02x]=%02x\n",
					__func__, (remote_alias_id+chn), (u8)p->idx, (u8)p->value);
		}
		if(ret)
			return ret;
	}
	return 0;
}

/**
 * Read Command for ControlChannel
 *
 * @param state
 * @param remote_i2c_id, (not ALIAS ID).
 * @param remote_idx
 * @param nW		1:8bit_mode, 2:16bit_mode
 * @param *value	buffer pointer
 * @param nR		number of read
 * @return 0:success others:error
 *
 * @note Read Command                                          \n
 * ------------                                                \n
 *  use REMOTE_I2C_ID.                                         \n
 *  max 8 bytes.                                               \n
 * @code
 *  step1. clear IRQ.
 *  step2. set remote_idx, remote_i2c_id.
 *  step3. set number of read with a command start flag.
 *  step4. check the Read Done flag on IRQ register. (R011[1])
 *  step5. check the read status register. (R431[2:0])
 *  step6. If fail, retry step1 to step5.
 *  step7. Read the data from R432,..R439.
 * @endcode
 *
 *  @see R030[+chn)[]	 IRQ. write 1 to clear IRQ                       \n
 *  @see R030(+chn)[5]	 IRQ2_1                                          \n
 *  @see	- Set when I2C remote read status (Done bit) is available,   \n
 *  @see	- host can then read back the status and data from CCH registers\n
 *
 *  @see R708[]	  remote idx MSB\n
 *  @see R709[]	  remote idx LSB\n
 *  @see R70A[]	  remote i2c_id\n
 *  @see R70B[3]	 Read Command trigger\n
 *  @see R70B[2:0]   (read bytes - 1)\n
 *
 *  @see R711[3:0]   Byte count of Preamble  \n
 *
 *  @see R731[]	  status of I2C read request command                \n
 *			- [3] Busy 0:Idle, 1:Busy                               \n
 *			- [2] CRC                                               \n
 *			- [1] Timeout. No ACK packet within Ack Window          \n
 *			- [0] Done. CRC and Timeout are valid only when Done==1.\n
 *  @see R732[]	  RDATA0\n
 *  ...		 ...\n
 *  @see R739[]	  RDATA7
 *
 */
STATIC int _ReadCC(struct raa279974_state *state,
	int chn, u8 remote_i2c_id, 
	u16 remote_idx,int nW, u8 *value, int nR)
{
	struct i2c_client *client = state->client;
	volatile u8 rStatus, irq;
	u8 page;
	int i, retry;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	if(nR > 8)
		nR = 8;

	ReadI2C(client, 0xff, &page);

	for(retry = 0; retry < CC_RETRY; retry++) {
		/* clear IRQ */
		WriteI2C(client, 0xFF, 0x00);
		WriteI2C(client, 0x30+chn, 0xFF);	//BKFYI 9972 uses R011[]

		/* set remote_id, idx, and read_byte */
		WriteI2C(client, 0xFF, 0x07+chn);
		if(nW > 1) {
			WriteI2C(client, 0x08, remote_idx);
			WriteI2C(client, 0x09, remote_idx >> 8);
		}
		else {
			WriteI2C(client, 0x09, remote_idx); 
		}
		WriteI2C(client, 0x0A, (remote_i2c_id) << 1); //BKFYI 9972 uses 7bit
		WriteI2C(client, 0x0B, 0x08 | (nR - 1));

		/* Check R030(+chn)[5]. Max 100mS */
		WriteI2C(client, 0xFF, 0x00);
		for(i=0; i < 100; i++) {
			ReadI2C(client, 0x30+chn, &irq);  //BKFYI 9972 use R011[1].
			if(irq & 0x20)
				break;
			usleep_range(1000, 1100);
		}
		if(i == 100) {
			WriteI2C(client, 0xFF, 0x07+chn);
			ReadI2C(client, 0x31, &rStatus);
			bk_pr_errxx("%s IRQ Err ch%d (%x) [%x] irq:%x rStatus:%02x\n", 
				__func__, chn, (remote_i2c_id+chn), remote_idx, irq, rStatus);
			WriteI2C(client, 0xff, page);
			return -1;
		}

		/* Check R731[0] Done flag, and R731[3:1] */
		WriteI2C(client, 0xFF, 0x07+chn);
		ReadI2C(client, 0x31, &rStatus);
		if ((rStatus & 0x0F) == 0x01)
			break;
		bk_pr_debug("%s ch%d (%02X) [%x] %d:%d rStatus 0x%x\n",
			__func__, chn,
			remote_i2c_id+chn, remote_idx,
			retry,i,rStatus);
	}
	/* read data on R(7+chn)32,... */
	for (i=0; i < nR; i++)
		ReadI2C(client, 0x32+i, value++);

	if (retry == CC_RETRY) {
		bk_pr_errxx("%s ch%d Err (%x) [%x] rStatus:%02x\n",
			__func__, chn,
			(remote_i2c_id+chn), remote_idx, rStatus);
		WriteI2C(client, 0xff, page);
		return -1;
	}

	WriteI2C(client, 0xff, page);

	return 0;
}

/**
 * CC read command
 *
 * @see _ReadCC
 *
 * @param state
 * @param chn
 * @param remote_i2c_id
 * @param idx
 * @param *value
 *	data pointer that will be read(8bit)
 * @return 0:success others:error
 */
STATIC int ReadCC(struct raa279974_state *state, int chn, u8 remote_i2c_id, u8 idx, volatile u8 *value)
{
	int ret;
	ret = _ReadCC(state, chn, remote_i2c_id, (u16)idx,1, (u8 *)value,1);
	if(ret)
		return ret;

	return 0;
}

/**
 * CC read command for WORD
 *
 * @param state
 * @param chn
 * @param remote_i2c_id
 * @param idx
 * @param *value
 *	data pointer that will be read(16bit)
 * @return 0:success others:error
 */
STATIC int ReadCCW(struct raa279974_state *state, int chn, u8 remote_i2c_id, u8 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadCC(state, chn, remote_i2c_id, (u16)idx,1, data,2);
	if(ret)
		return ret;

	*value  = data[0]; *value <<= 8;
	*value |= data[1];
	return 0;
}

/**
 * CC read command for 1Byte Index + 2Byte data on LittleEndian
 *
 * @param state
 * @param chn
 * @param remote_i2c_id
 * @param idx
 * @param *value
 *	data pointer that will be read(16bit)
 * @return 0:success others:error
 */
STATIC int ReadCC_12LE(struct raa279974_state *state, int chn, u8 remote_i2c_id, u8 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadCC(state, chn, remote_i2c_id, idx,1, data,2);
	if(ret)
		return ret;

	*value  = data[1]; *value <<= 8;
	*value |= data[0];
	return 0;
}

/**
 * CC read command for DWORD
 *
 * @param state
 * @param chn
 * @param remote_i2c_id
 * @param idx
 * @param *value
 *	data pointer that will be read(32bit)
 * @return 0:success others:error
 */

STATIC int ReadCCDW(struct raa279974_state *state, int chn, u8 remote_i2c_id, u8 idx, u32 *value)
{
	u8 data[4];
	int ret;

	ret = _ReadCC(state, chn, remote_i2c_id, (u16)idx,1, data,4);
	if(ret)
		return ret;

	*value  = data[0]; *value <<= 8;
	*value |= data[1]; *value <<= 8;
	*value |= data[2]; *value <<= 8;
	*value |= data[3];
	return 0;
}

/**
 * CC read command for 2Byte Index + 2Byte data on LittleEndian
 */
STATIC int ReadCC_22(struct raa279974_state *state, int chn, u8 remote_i2c_id, u16 idx, u16 *value)
{
	u8 data[2];
	int ret;

	ret = _ReadCC(state, chn, remote_i2c_id, idx,2, data,2);
	if(ret)
		return ret;
	
	*value  = data[0]; *value <<= 8;
	*value |= data[1];
	return 0;
}

/**
 * CC read command for 2Byte Index + 4Byte data on LittleEndian
 */
STATIC int ReadCC_24(struct raa279974_state *state, int chn, u8 remote_i2c_id, u16 idx, u32 *value)
{
	u8 data[4];
	int ret;

	ret = _ReadCC(state, chn, remote_i2c_id, idx,2, data,4);
	if(ret)
		return ret;
	
	*value  = data[0]; *value <<= 8;
	*value |= data[1]; *value <<= 8;
	*value |= data[2]; *value <<= 8;
	*value |= data[3];
	return 0;
}

//-------------------------------------------------------------------
// DUMP
//-------------------------------------------------------------------

/**
 * dump raa279974 registers
 */
STATIC void DumpI2CPage(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u8 data[16];
	int i, j;

	if(state->is_dummy || state->debug == 0)
		return;

	for(i=0; i < 16; i++) {
		for(j=0; j < 16; j++)
			ReadI2C(client, i*16+j, (volatile u8 *)&data[j]);

		bk_pr_debug("%02X: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
		i << 4, 
		data[0],data[1],data[2],data[3],data[4],data[5],data[6],data[7],
		data[8],data[9],data[10],data[11],data[12],data[13],data[14],data[15]);
	}
}

/**
 * dump client registers
 */
STATIC void DumpClientI2CPage(struct raa279974_state *state, u16 i2c_addr)
{
	struct i2c_client *client = state->client;
	u8 data[16];
	int i, j;

	if(state->is_dummy || state->debug == 0)
		return;

	for(i=0; i < 16; i++) {
		for(j=0; j < 16; j++)
			ReadClientI2C(client, i2c_addr, i*16+j, &data[j]);

		bk_pr_debug("%02X: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
		i << 4,
		data[0],data[1],data[2],data[3],data[4],data[5],data[6],data[7],
		data[8],data[9],data[10],data[11],data[12],data[13],data[14],data[15]);
	}
}

/**
 * dump CCH registers
 */
STATIC int DumpCCPage(struct raa279974_state *state, int chn, u16 i2c_addr)
{
	u8 data[16];
	int i, j;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	for(i=0; i < 16; i++) {
		for(j=0; j < 2; j++) {
			ret = _ReadCC(state, chn, i2c_addr, (u16)(i*16+j*8),1, &data[j*8], 8);
			if(ret) {
				bk_pr_errxx("%s Fail _ReadCC at 0x%02X\n",__func__, i*16+j*8);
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
 * dump CC register on multi mode
 * use idx on the write_arry
 *
 * p->mode                         \n
 *    22 index:2bytes data:2bytes  \n
 *    24 index:2bytes data:4bytes  \n
 *    else index:1byte  data:1byte
 */ 
STATIC int DumpCC_multi_array(struct raa279974_state *state,
	int chn, u16 remote_id,
	const struct multi_i2c_array_str *array)
{
	const struct multi_i2c_array_str *p = array;
	u8 data[4];
	u32 value;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	if(p == NULL || p->mode == 0) {
		bk_pr_err("%s Invalid format!\n",__func__);
		return 1;
	}

	while(1) {
		p++;
		if(p == NULL || p->mode == 0)
			break;

		if(p->mode == 22) {
			ret = ReadCC_22(state, chn, remote_id, p->idx, (u16 *)&value);
			if(ret) {
				bk_pr_errxx("%s Err ID:%x mode:%d idx:%x\n", __func__,
					remote_id, p->mode, p->idx);
				return ret;
			}
			bk_pr_debug("\t%04X=%04X\n",p->idx, (u16)value);
		}
		else if(p->mode==24) {
			ret = ReadCC_24(state, chn, remote_id, p->idx, &value);
			if(ret) {
				bk_pr_errxx("%s Err ID:%x mode:%d idx:%x\n", __func__,
					remote_id, p->mode, p->idx);
				return ret;
			}
			bk_pr_debug("\t%04X=%08X\n",p->idx, value);
		}
		else {
			ret = ReadCC(state, chn, remote_id, (u8)p->idx, &data[0]);
			if(ret) {
				bk_pr_errxx("%s Err ID:%x mode:%d idx:%x\n", __func__,
					remote_id, p->mode, p->idx);
				return ret;
			}
			bk_pr_debug("\t%02X=%02X\n",(u8)p->idx, data[0]);
		}
	}
	return 0;
}

/**
 * dump registers for all device
 *
 * @param state
 * @param chn
 *
 * @code
 * dump 9974
 * dump 8843 if state->panel
 * dump 9971 on chn
 * dump SIL9135 on chn
 * dump TC358748 on chn
 * @endcode
 */
STATIC int DumpRegisters(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	u8 page;
	int i;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;

	/* 9974 */
	ReadI2C(client, 0xff, &page);
	for(i=0; i <= 0x0A; i++) {
		WriteI2C(client, 0xff, (u8)i);
		bk_pr_debug("9974 ---page:%X---", i);
		DumpI2CPage(state);
	}
	WriteI2C(client, 0xff, page);

	/* 8842 */
	if(state->panel) {
		ReadClientI2C(client, I2C_ID_8842, 0xff, &page);
		for(i=0; i <= 6; i++) {
			WriteClientI2C(client, I2C_ID_8842, 0xff, (u8)i);
			bk_pr_debug("8842 ---page:%d---", i);
			DumpClientI2CPage(state, I2C_ID_8842);
		}
		WriteClientI2C(client, I2C_ID_8842, 0xff, page);
	}

	if(state->cch[chn] != CCH_ENABLED)
		return 0;

	/* 9971 */
	ret = ReadCC(state, chn, I2C_ID_9971, 0xff, &page);
	if(ret) {
		bk_pr_errxx("%s:%d Err\n",__func__,__LINE__);
		return -1;
	}
	for(i=0; i < 1; i++) {
		WriteCC(state, chn, ALIAS_ID_9971, 0xff, (u8)i);
		bk_pr_debug("9971 ch%d ---page:%d---", chn, i);
		ret = DumpCCPage(state, chn, I2C_ID_9971);
		if(ret) {
			bk_pr_errxx("%s:%d Err\n",__func__,__LINE__);
			return -1;
		}
	}
	WriteCC(state, chn, ALIAS_ID_9971, 0xff, page);

	if(state->vid_source[chn] == 1) {
		/* SIL9135 */
		bk_pr_debug("SIL 9136 ch%d------",chn);
		ret = DumpCCPage(state, chn, I2C_ID_SIL9135);
		if(ret) {
			bk_pr_errxx("%s:%d Err\n",__func__,__LINE__);
			return -1;
		}

		if(state->vid_media[chn] == 2) {
			/* TC358748 */
			bk_pr_debug("TC358748 ch%d------", chn);
			switch(state->vid_format[chn]) {
			case AHL_VIDEO_ID_1280X720P30_37M:
				ret = DumpCC_multi_array(state, chn, I2C_ID_TC358748, TC358748_720p30_37M);
				break;
			case AHL_VIDEO_ID_1280X720P60:
			case AHL_VIDEO_ID_1280X720P59_94:
				ret = DumpCC_multi_array(state, chn, I2C_ID_TC358748, TC358748_720p60);
				break;
			case AHL_VIDEO_ID_1920X1080P30:
				ret = DumpCC_multi_array(state, chn, I2C_ID_TC358748, TC358748_1080p30);
				break;
			case AHL_VIDEO_ID_1280X720P30_74M:
				ret = DumpCC_multi_array(state, chn, I2C_ID_TC358748, TC358748_720p30_74M);
				break;
			default:
				ret = DumpCC_multi_array(state, chn, I2C_ID_TC358748, TC358748_720p60);
				break;
			}
			if(ret) {
				bk_pr_errxx("%s:%d Err\n",__func__,__LINE__);
				return -1;
			}
		}
	}
	return 0;
}



/*
 * ==================================================================
 * HW routines
 *
 * Page0
 * Page1,2,3,4 for AHL. PageF for Broadcast. R1(+chn)XX.
 * Page5 for CVBS
 * Page6 for MIPITX
 * Page7,8,9,A for CCH. PageE for Broadcast. R7(+chn)XX.
 *
 * CCH client OX01F
 * CCH client SIL9135
 * CCH client TC358748
 * CCH client raa289971 AHLTX. I2C Master for OX01F,SIL9135,TC358748.
 * client raa278842 Panel Controller
 * ==================================================================
 */

/*
 * ----------Page0.--------------------------------------------------
 *
 */

/**
 * read ID & enable the dummy mode if failed
 * @return 0. \n
 *	If you want to stop without dummy mode, return -ENODEV.
 *
 * @see R000[] device_ID 0x74
 * @see R001[] revision_ID 0x00
 */
STATIC int raa279974_check_chip_id(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u8 id, rev;
	int ret;

	ret = WriteI2C(client, 0xFF, 0);
	if(ret) {
		bk_pr_debug("%s:%d Broken I2C\n",__func__,__LINE__);
		goto SOMETHING_WRONG;
	}
	ret = ReadI2C(client, 0x00, &id);
	if(ret) {
		bk_pr_debug("%s:%d Broken I2C\n",__func__,__LINE__);
		goto SOMETHING_WRONG;
	}

	/* -------------------------------------------------------------- 
	 * After this, I will not check the return value of WriteI2C() and ReadI2C() 
	 * except, raa279974_mipitx_wait_signal().
	 * -------------------------------------------------------------- */

	if (id != RAA279974_CHIP_ID) {
		bk_pr_info("raa279974 is not found, chip id reg 0x00 = 0x%x.\n", id);
		pr_err(" ***enable dummy to debug***\n");
		state->is_dummy=1;
		return 0; 
		/* If you do not want the dummy, return -ENODEV; */
	}
	ReadI2C(client, 0x01, &rev);
	pr_info("Renesas raa279974 id:%2X rev:%2X is found.\n",id, rev);
	return 0;

SOMETHING_WRONG:
	bk_pr_info("raa279974 ***Enable dummy***\n");
	state->is_dummy = 1;
	return 0;
	/* If you do not want the dummy, return -ENODEV; */
}

/**
 * software reset
 *
 * @see R002[0] SYS_SW_RSTN	whole chip software reset (active Low)
 */
STATIC int raa279974_sw_reset(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u8 val, page;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xFF, &page);

	WriteI2C(client, 0xff, 0);
	ReadI2C(client, 0x02, &val);
	WriteI2C(client,0x02, val & ~0x01);
	WriteI2C(client,0x02, val |  0x01);

	WriteI2C(client, 0xFF, page);

	return 0; 
}


/**
 * control MIPITX DPHY_Reset
 *
 * @see R002[1] DPHY_SW_RSTN
 * @see         Soft Reset for MIPI DPHYI, active low
 * @see         0:Reset 1:Normal
 */
STATIC void raa279974_mipitx_dphy_reset(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u8 val, page;

	if(state->is_dummy)
		return;

	bk_pr_debug("%s\n",__func__);

	ReadI2C(client, 0xFF, &page);
	
	WriteI2C(client, 0xff, 0);
	ReadI2C(client, 0x02, &val);
	WriteI2C(client, 0x02, val & ~0x02);
	WriteI2C(client, 0x02, val |  0x02);

	WriteI2C(client, 0xFF, page);
}

/**
 * reset MIPITX CSI_Reset
 *
 * @see R002[2] MIPITX_SW_RSTN
 * @see         MIPITX software reset (active Low).
 * @see         0:Reset 1:Normal
 *
 * @code
 * example:
 *	raa279974_mipitx_csi_reset(state, 0);
 *	do something
 *  raa279974_mipitx_csi_reset(state, 1);
 * @endcode
 * @see On 9972, it was R002[4]
 */
STATIC void raa279974_mipitx_csi_reset(struct raa279974_state *state, int flag_set)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return;

	WriteI2C(client, 0xff, 0); 
	ReadI2C(client, 0x02, &bTemp);
	if(flag_set)	bTemp |=  0x04;
	else			bTemp &= ~0x04;
	WriteI2C(client, 0x02, bTemp);
}

/*
 * R002[7:4]   CCH_SW_RSTN   Soft Reset for each Control Channel, active low. CH3 to CH0
 * R002[3]	 BT_SW_RSTN	Soft Reset for BT1120/BT656 Output Mux, active low
 */

/*
 * R003[7:4] AHL_SW_RSTN
 * R003[3:0] AFE_SW_RTSN
 */

/**
 * read 9974 MIPI PLL value
 *
 * On 720P30 4CH 4Lane,
 *  9974 vco:594 pxclk:37 byteclk:74
 *
 * @see R0F0[7:6]	Pmipi   0:1 1:2 2:4 3:8 BCLK = vco / Pmipi.
 * @see R0F1[4:0]	PLL_P1  P1 value = R+1. PXL = vco / P1 / 2.
 * @see R0F2[4:0]	PLL_PRE N value = R+1.
 * @see R0F3[4:0]	PLL_FB  M value = R+1.
 *
 * @see F0F6[3]     PLL Frequency Lock
 *
 */
STATIC void raa279974_mipitx_read_pll(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;
	u8 N,M,P1div,Pmipi;
	u32 vco, pxclk, byteclk;
	volatile u8 bTemp;

	if(state->is_dummy || state->debug == 0)
		return;

	ReadI2C(client, 0xFF, &page);

	WriteI2C(client, 0xFF, 0);

	ReadI2C(client, 0xF0, &bTemp);
	bTemp &= 0xC0;
	bTemp >>= 6;
	Pmipi = 1 << bTemp;
	
	ReadI2C(client, 0xF1, &bTemp);
	bTemp &= 0x1F;
	P1div = bTemp +1;

	ReadI2C(client, 0xF2, &bTemp);
	bTemp &= 0x1F;
	N = bTemp +1;

	ReadI2C(client, 0xF3, &bTemp);
	M = bTemp +1;

	vco = 27 * M / N;
	pxclk = vco / P1div / 2;
	byteclk = vco / Pmipi / 8;

	ReadI2C(client, 0xF6, &bTemp);

	bk_pr_debugxx("9974 vco:%d pxclk:%d byteclk:%d FLock:%d\n",
		vco, pxclk, byteclk, bTemp & 0x08 ? 1:0 );

	WriteI2C(client, 0xFF, page);
	return;
}

#if 0
/**
 * test only
 * the table already have a proper pll values. 
 * We do not need update HW
 */
STATIC int raa279974_mipitx_write_pll(struct raa279974_state *state,
	int p1div, int n, int m, int pmipi)
{
	struct i2c_client *client = state->client;
	u8 temp0, temp1, temp2, temp3, temp4;
	int pxl;
	u8 page;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xFF, &page);
		
	WriteI2C(client, 0xFF, 0);
	ReadI2C(client,0xF4, &temp4);
	WriteI2C(client, 0xF4, temp4 | 0x80); /* PLL power set */

	ReadI2C(client,0xF0, &temp0);
	temp0 &= 0x3F;
	pmipi /= 8;
	switch(pmipi) {
	case 1:
		WriteI2C(client, 0xF0, temp0);
		break;
	case 2:
		WriteI2C(client, 0xF0, temp0 | 0x40);
		break;
	case 4:
		WriteI2C(client, 0xF0, temp0 | 0x80);
		break;
	case 8:
		WriteI2C(client, 0xF0, temp0 | 0xC0);
		break;
	}

	ReadI2C(client,0xF1, &temp1);
	temp1 &= 0xE0;
	WriteI2C(client, 0xF1, temp1 | (p1div/2 -1));
	ReadI2C(client,0xF2, &temp2);
	temp2 &= 0xE0;
	WriteI2C(client, 0xF2, temp2 | (n -1));
	temp3 = 0;
	WriteI2C(client, 0xF3, temp3 | ((m -1) << 1));

	pxl = (int)(state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock / 1000);
	if(pxl > 27000) {
		m /= 2;
		WriteI2C(client, 0xF3, (temp3 | 0x01) | ((m -1) << 1));
	}

	ReadI2C(client,0xF0, &temp0);
	ReadI2C(client,0xF1, &temp1);
	ReadI2C(client,0xF2, &temp2);
	ReadI2C(client,0xF3, &temp3);
	bk_pr_debug("  =>R0F0:%02x R0F1:%02x R0F2:%02x R0F3:%02x\n",
		temp0,temp1,temp2,temp3);

	ReadI2C(client,0xF4, &temp4);
	WriteI2C(client, 0xF4, temp4 & ~0x80); /* PLL power clear */
	
	WriteI2C(client, 0xFF, page);
	return 0;
}
#endif


/*
 * ----------Page1,2,3,4 for AHL. PageF for AHL Broadcast.-----------
 *
 */

/**
 * check AHL signal
 *
 * @param state
 * @param chn
 * @return 0:success 1:fail
 *
 * @see R1(+chn)80[3] S_NoVideo
 * @see R1(+chn)80[2] S_NoVSync
 * @see R1(+chn)80[1] S_HLock
 * @see R1(+chn)80[0] S_VLock 
 * @see R1(+chn)90[3] CLock
 *
 */
STATIC bool raa279974_ahl_has_signal(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	u8 r80,r90;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return 1;
	}

	if(chn > RAA279974_PORT3_AHL)
		return 0; /* I don't care, just do not read registers */

	WriteI2C(client, 0xFF,0x01+chn);
	ReadI2C(client, 0x80, &r80);
	if((r80 & 0x0F) == 0x03) {
		ReadI2C(client, 0x90, &r90);
		if(r90 & 0x08)
			return 0; /* success */
	}
	bk_pr_debug("%s ch%d failed with r80:%02x r90:%02x\n", __func__, chn, r80, r90);
	return 1;
}
/**
 * check AHL signal without ColorLock
 */
#if 0
static bool raa279974_ahl_has_signal_wo_C(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return 1;
	}
	if(chn > RAA279974_PORT3_AHL)
		return 0; /* I don't care, just do not read registers */

	WriteI2C(client, 0xFF,0x01+chn);
	ReadI2C(client, 0x80, &bTemp);
	if((bTemp & 0x0F) == 0x03) {
		return 0; /* success */
	}
	return 1;
}
#endif

/**
 * wait AHL signal
 *
 * @param state
 * @param chn
 * @param wait(1ms unit)
 *
 * @see R1(+chn)80[3] S_NoVideo
 * @see R1(+chn)80[2] S_NoVSync
 * @see R1(+chn)80[1] S_HLock
 * @see R1(+chn)80[0] S_VLock 
 * @see R1(+chn)90[3] ColorLock
 * @return 0:success
 */
STATIC int raa279974_ahl_wait_signal(struct raa279974_state *state, int chn, int wait)
{
	struct i2c_client *client = state->client;
	volatile u8 bStatus, bChroma;
	int i;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return 1;
	}
	if(chn > RAA279974_PORT3_AHL)
		return 0; /* I don't care, just do not read registers */

	WriteI2C(client, 0xFF,0x01+chn);
	for(i=0; i < wait; i++) {
		ReadI2C(client, 0x80, (u8 *)&bStatus);
		 if((bStatus & 0x0F) ==0x03) {
			ReadI2C(client, 0x90, &bChroma);
			if(bChroma & 0x08) {
				bk_pr_debug("%s ch%d Signal at %dms!\n",__func__, chn, i);
				return 0; /* success */
			}
		}
		usleep_range(1000,1100); 
	}
	if(chn==0) {
		/* at cold-boot, it takes 250ms~307ms. BKFIY: I am not sure it was used waitFrame or not */
		for(i=0; i < wait; i++) {
			ReadI2C(client, 0x80, (u8 *)&bStatus);
			 if((bStatus & 0x0F) ==0x03) {
				ReadI2C(client, 0x90, &bChroma); 
				if(bChroma & 0x08) {
					bk_pr_debug("%s ch%d Signal at %dms!\n",__func__, chn, i+wait);
					return 0; /* success */
				}
			}
			usleep_range(1000,1100); 
		}
	}
	//BKFYI, use bk_pr_err() during development.
	bk_pr_errxx("%s ch%d NoSignal! R%d80:0x%x(????0011) R%d90:0x%x(????1???) \n",__func__, chn,
		1+chn, bStatus, 1+chn, bChroma);
	return i;
}

/**
 * read input video format(hTotal & vTotal) and print. (debug only)
 *
 * @param state
 * @param chn
 * 
 * @see R1(+chn)85[]R1(+chn)86[] hTotal
 * @see R1(+chn)8E[]R1(+chn)8F[] vTotal
 * @code
 * ex:
 *  9974 ch3 total:1650x750 8bit BUS
 * @endcode
 */
STATIC void raa279974_ahl_print_video_size(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	u16 hTotal, vTotal;
	u8 page;

	if(chn > RAA279974_PORT3_AHL)
		return;

	if(state->is_dummy || state->debug == 0)
		return;

	ReadI2C(client, 0xff, &page);
	WriteI2C(client, 0xff, 1+chn);

	ReadI2CW(client, 0x85, &hTotal);
	ReadI2CW(client, 0x8E, &vTotal);

	if(is_double_clk(state, chn))
		bk_pr_debugxx("9974 ch%d total:%dx%d on 8bit BUS\n",
			chn, (hTotal / 2) + (hTotal % 2), vTotal);
	else
		bk_pr_debugxx("9974 ch%d total:%dx%d\n", chn, hTotal, vTotal);

	WriteI2C(client, 0xff, page);
	return;
}

/**
 * calibration for AHL channel
 *
 * Use 100ms.
 *
 * @param state
 * @param chn
 *
 * @see R1(+chn)99[2]  1:AFE data compensation on
 * @see R1(+chn)99[0]  1:AFE calibration on
 * 
 * @see R543[0]  1:Enable DETSTUS for decoder video loss
 */
STATIC void raa279974_ahl_ch_calib(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	volatile u8 bTemp;
	u8 page;
	int ret;

	if(state->is_dummy)
		return;
	if(chn > RAA279974_PORT3_AHL)
		return; /* I don't care, just do not read registers */

#if 0 //BKFYI: I do not want to use wait_signal!!!!
	ret = raa279974_ahl_wait_signal(state, chn, 10);
	if(ret) {
		bk_pr_debug("%s ch%d Video Lock wait failed...\n",__func__, chn);
		return;
	}
#else
	ret = raa279974_ahl_has_signal(state, chn);
	if(ret) {
		bk_pr_debug("%s ch%d Video Lock failed...\n",__func__, chn);
		return;
	}
#endif

	ReadI2C(client, 0xFF, &page);

	WriteI2C(client, 0xFF, 0x05);
	ReadI2C(client, 0x43, &bTemp);
	WriteI2C(client, 0x43, bTemp & ~0x01);	/* clear DSTS */
	
	WriteI2C(client, 0xFF, 0x01+chn);
	ReadI2C(client, 0x99, &bTemp);
	WriteI2C(client, 0x99, bTemp | 0x01);	/* set CAL */
	msleep(100);	/* Use 2frames, need 3frames */
	WriteI2C(client, 0x99, bTemp & ~0x01);	/* clear CAL */
			 
	WriteI2C(client, 0xFF, 0x05);
	ReadI2C(client, 0x43, &bTemp);
	WriteI2C(client, 0x43, bTemp | 0x01);	/* set DSTS */

	WriteI2C(client, 0xFF, 0x01+chn);
	ReadI2C(client, 0x99, &bTemp);
	WriteI2C(client, 0x99, bTemp & ~0x04);	/* comp OFF */
	WriteI2C(client, 0x99, bTemp | 0x04);	/* comp ON */

	WriteI2C(client, 0xFF, page);

	return;
}

/**
 * set pre_amp_gain
 *
 * @param state
 * @param chn
 * @param xValue
 * @see R1(+chn)B7[7:6] PRE_AMP
 */
STATIC int raa279974_ahl_pre_amp_gain(struct raa279974_state *state, int chn, int xValue)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return 0;

	if(chn > 3 || xValue > 3)
		return 0;

	WriteI2C(client, 0xff, chn+1);
	ReadI2C(client, 0xB7, &bTemp);
	bTemp &= 0x3F;
	bTemp |= (xValue << 6);
	WriteI2C(client,0xB7, bTemp);

	return 0;
}

/**
 * IE HUE
 *
 * internally use state->input
 *
 * @param state
 * @param value
 * @see R1(+chn)C0(RFC0 for Broadcast) or R515
 */
STATIC int raa279974_ie_write_HUE(struct raa279974_state *state, u8 value)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	tmp = value;
	/*convert SW to HW*/
	if(tmp==32)       tmp = 32;     /*32    =>32    */
	else if(tmp < 32) tmp += 33;    /*0..31 =>33..63*/
	else              tmp -= 33;    /*33..63=>0..31 */

	if(state->input == RAA279974_PORT_AFE) {
		WriteI2C(client, 0xFF, 0x05);
		WriteI2C(client, RAA279974_AFE_HUE,tmp);
	}
	else {
		if(state->input == RAA279974_PORT_CSI2)
			WriteI2C(client, 0xFF, 0x0F);
		else
			WriteI2C(client, 0xFF, 1 + state->input);
		WriteI2C(client, RAA279974_IA_HUE,tmp);
	}

	return 0;
}

/**
 * IE CONTRAST
 *
 * internally use state->input
 *
 * @param state
 * @param value
 * @see R1C1(RFC1) or R511
 */
STATIC int raa279974_ie_write_CONTRAST(struct raa279974_state *state, u8 value)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		WriteI2C(client, 0xFF, 0x05);
		WriteI2C(client, RAA279974_AFE_CONTRAST_Y,value);
	}
	else {
		if(state->input == RAA279974_PORT_CSI2)
			WriteI2C(client, 0xFF, 0x0F);
		else
			WriteI2C(client, 0xFF, 1 + state->input);
		WriteI2C(client, RAA279974_IA_CONTRAST_Y,value);
	}
	return 0;
}

/**
 * IE SATURATION
 *
 * internally use state->input
 *
 * @param state
 * @param value
 * @see R1C2(RFC2) or R513
 * @see R1C3(RFC3) or R514 
 */
STATIC int raa279974_ie_write_SATURATION(struct raa279974_state *state, u8 value)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		WriteI2C(client, 0xFF, 0x05);
		WriteI2C(client, RAA279974_AFE_CONTRAST_CB,value);
		WriteI2C(client, RAA279974_AFE_CONTRAST_CR,value);
	}
	else {
		if(state->input == RAA279974_PORT_CSI2)
			WriteI2C(client, 0xFF, 0x0F);
		else
			WriteI2C(client, 0xFF, 1 + state->input);
		WriteI2C(client, RAA279974_IA_CONTRAST_CB,value);
		WriteI2C(client, RAA279974_IA_CONTRAST_CR,value);
	}
	return 0;
}

/**
 * IE BRIGHTNESS
 *
 * internally use state->input
 *
 * @param state
 * @param value
 * @see R1C4(RFC4) or R510
 */
STATIC int raa279974_ie_write_BRIGHTNESS(struct raa279974_state *state, u8 value)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		WriteI2C(client, 0xFF, 0x05);
		WriteI2C(client, RAA279974_AFE_BRIGHTNESS_Y,value);
	}
	else {
		if(state->input == RAA279974_PORT_CSI2)
			WriteI2C(client, 0xFF, 0x0F);
		else
			WriteI2C(client, 0xFF, 1 + state->input);
		WriteI2C(client, RAA279974_IA_BRIGHTNESS_Y,value);
	}
	return 0;
}

/**
 * IE SHARPNESS
 *
 * internally use state->input
 *
 * @param state
 * @param value
 * @see R1C5(RFC5) or R512
 */
STATIC int raa279974_ie_write_SHARPNESS(struct raa279974_state *state, u8 value)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	if(state->input == RAA279974_PORT_AFE) {
		WriteI2C(client, 0xFF, 0x05);
		ReadI2C(client, RAA279974_AFE_SHARPNESS, &tmp);
		tmp &= 0xF0;
		WriteI2C(client, RAA279974_AFE_SHARPNESS,tmp | value);
	}
	else {
		if(state->input == RAA279974_PORT_CSI2)
			WriteI2C(client, 0xFF, 0x0F);
		else
			WriteI2C(client, 0xFF, 1 + state->input);
		ReadI2C(client, RAA279974_IA_SHARPNESS, &tmp);
		tmp &= 0xF0;
		WriteI2C(client, RAA279974_IA_SHARPNESS,tmp | value);
	}
	return 0;
}


/*
 * ----------Page5 for CVBS(AFE)-------------------------------------
 *
 */
#if 0
STATIC int raa279974_afe_read_status(struct raa279974_state *state, u8 *status)
{
	struct i2c_client *client = state->client;
	u8 page, tmp;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xff, &page);
	WriteI2C(client, 0xFF, 5);
	ReadI2C(client, RAA279974_AFE_STATUS_REG, (u8 *)&tmp);
	WriteI2C(client, 0xff, page);
	*status = tmp; /* save */
	return 0;
}
#endif

/**
 * wait Locked signal on AFE.
 *
 * wait 100*10ms
 *
 * @see R501[7] VDLoss
 * @see R501[6] HLock
 * @see R501[5] SLock
 * @see R501[3] VLock
 * @return 0:found Locked signal. 1:VDLoss. other:Failed.
 */
STATIC int raa279974_afe_wait_signal(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;

	if(state->is_dummy || state->input != RAA279974_PORT_AFE)
		return 0;

	WriteI2C(client, 0xFF,0x05);
	for(i=0; i < 100; i++) {
		ReadI2C(client, 0x01, (u8 *)&tmp);
		if(tmp & 0x80) {
			bk_pr_err("%s VDLoss!\n",__func__);
			return 1;
		}
		tmp &= 0x68;	/* 0110-1000 */
		 if(tmp ==0x68) {
			bk_pr_debug("%s Signal at %d0ms!\n",__func__,i);
			return 0;  /* success */
		}
		usleep_range(10000,11000); /* 10ms */
	}
	/* BKFYI use bk_pr_err() during development */
	bk_pr_errxx("%s NoSignal!\n",__func__);
	return i;
}

#if 0
/**
 * wait field to generate TOP/BOTTOM field order.
 * removed, because raa279974 provides the top/bottom field order.
 * Use, field-even-num = <1> on DTS file.
 *
 * @param f	 field
 *
 * @see R501[7] VDLoss
 * @see R501[4] FIELD 0:Even 1:Odd
 */
STATIC void raa279974_afe_wait_field(struct raa279974_state *state, int f)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	u8 page;

	if(state->is_dummy || state->input != RAA279974_PORT_AFE)
		return;

	ReadI2C(client, 0xff, &page);
	WriteI2C(client, 0xFF, 5);
	if(f) {
		while(1) {
			ReadI2C(client, RAA279974_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279974_AFE_STATUS_VDLOSS) {
				WriteI2C(client, 0xff, page);
				return;
			}
			if((tmp & RAA279974_AFE_STATUS_FIELD) ==0)
				break;
		}
		while(1) {
			ReadI2C(client, RAA279974_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279974_AFE_STATUS_VDLOSS) {
				WriteI2C(client, 0xff, page);
				return;
			}
			if(tmp & RAA279974_AFE_STATUS_FIELD) {
				//usleep_range(4100,4200); /* 4.166ms */
				break;
			}
		}
	}
	else {
		while(1) {
			ReadI2C(client, RAA279974_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279974_AFE_STATUS_VDLOSS) {
				WriteI2C(client, 0xff, page);
				return;
			}
			if(tmp & RAA279974_AFE_STATUS_FIELD)
				break;
		}
		while(1) {
			ReadI2C(client, RAA279974_AFE_STATUS_REG, (u8 *)&tmp);
			if(tmp & RAA279974_AFE_STATUS_VDLOSS) {
				WriteI2C(client, 0xff, page);
				return;
			}
			if((tmp & RAA279974_AFE_STATUS_FIELD) ==0) {
				//usleep_range(4100,4200); /* 4.166ms */
				break;
			}
		}
	}
	WriteI2C(client, 0xff, page);
}
#endif

/**
 * print current field value
 *
 * @param state
 * @param func caller
 * @see R501 [7]VDLoss [6]HLOCK [5]SLOCK [4] EVEN field [3]VLOCK
 */
STATIC void raa279974_afe_print_field(struct raa279974_state *state, const char *func)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return;

	WriteI2C(client, 0xFF, 5);
	ReadI2C(client, RAA279974_AFE_STATUS_REG, &tmp);
	bk_pr_debug("%s Field:%d:%d\n", func, state->afe_field, tmp & 0x10 ? 1:0);
}

/**
 * read AFE(CVBS) status
 *
 * @param signal. If NULL, ignore. if VDLOSS, return V4L2_IN_ST_NO_SIGNAL. 
 * @param std	 If NULL, ignore. return STD. If signal was NO_SIGNAL, ignore.
 *
 * @see R501[]	DECODER_STATUS
 * @see R51C[]	DECODER STANDARD SELECTION
 */
STATIC int raa279974_afe_status(struct raa279974_state *state, u32 *signal, v4l2_std_id *std)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy) {
		if(signal)
			*signal = 0; /* default */
		if (std)
			*std = V4L2_STD_NTSC; /* default */
		return 0;
	}

	WriteI2C(client, 0xFF, 5);
	ReadI2C(client, RAA279974_AFE_STATUS_REG, &tmp);
	if(signal) {
		*signal = 0;
		if((tmp & RAA279974_AFE_STATUS_NOSIGNAL_MASK)
		  != RAA279974_AFE_STATUS_LOCK) {
			*signal = V4L2_IN_ST_NO_SIGNAL;
			pr_debug("%s NO_SIGNAL\n",__func__);
		}
	}
	if (!std)
		return 0;

	ReadI2C(client, RAA279974_AFE_STD_REG, &tmp);
	tmp &= RAA279974_AFE_STD_MASK;
	if(tmp == RAA279974_AFE_STD_PAL 
	|| tmp == RAA279974_AFE_STD_SECAM 
	|| tmp == RAA279974_AFE_STD_PAL_CN) {
		bk_pr_debug("%s PAL\n",__func__);
		*std = V4L2_STD_PAL;
	}
	else if(tmp == RAA279974_AFE_STD_INVALID) {
		pr_debug("%s InvalidSTD\n",__func__);
		*std = V4L2_STD_UNKNOWN;
	} else {
		bk_pr_debug("%s NTSC\n",__func__);
		*std = V4L2_STD_NTSC;
	}

	return 0;
}

/**
 * wait stable CVBS signal
 *
 * BK231024. PAL does not work. No V, C.
 *
 * @see R501 see raa279974_afe_wait_signal()
 * @see R501[4] FIELD 0:Even 1:Odd
 * @see R51C[7] 1:Detection in progress
 * @see R530[7:5] SID,PID,FSC
 *
 */
STATIC int raa279974_afe_wait_stable_std(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 r501,r51c,r530;
	int i;
	int count;

	if(state->is_dummy)
		return 0;

	WriteI2C(client, 0xFF,0x05);
	count=0;
	for(i=0; i < 100; i++) {
		ReadI2C(client, 0x1C, (u8 *)&r51c);
		if((r51c & 0x80) == 0) {
			ReadI2C(client, 0x01, (u8 *)&r501);
			ReadI2C(client, 0x30, (u8 *)&r530);
			if((r501 & 0x40)		/* HLock */
			&& (r530 & 0xE0)==0) {	/* SID,PID and FSC */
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
	/* BKFYI use bk_pr_err() during development */
	bk_pr_errxx("%s Failed!\n",__func__);
	state->afe_field=1; /* default */
	return i;
}


/*
 * ----------Page6 for MIPITX----------------------------------------
 *
 */

/**
 * control MIPITX Power
 *
 * @see R670[7] PD_mipi 0:PowerUp, 1:PowerDown
 *
 * @code
 * on the check routine
 * --------------------
 *  raa279974_mipitx_power on:1
 *  raa279974_mipitx_wait_signal 8ms height:2040
 *  9974 PIC_HEIGHT=1440/2 loop:11 8bit BUS
 *  raa279974_mipitx_power on:0
 *
 * on the application
 * ------------------
 *  raa279974_ops_core_s_power on:1
 *  raa279974_mipitx_power on:1
 *  raa279974_ops_get_format Active pad:4
 *  raa279974_ops_get_format 1280x720 UYVY_2X8 NONE:1 + state->input:4 4Lane @100/6000
 *  rcsi2_s_stream enable:1 stream_count:0
 *  ...
 *  rcsi2_s_stream enable:0 stream_count:1
 *  raa279974_ops_s_stream enable:0
 *  raa279974_ops_core_s_power on:0
 *  raa279974_mipitx_power on:0
 * @endcode
 */
STATIC void raa279974_mipitx_power(struct raa279974_state *state, bool flag_on)
{
	struct i2c_client *client = state->client;
	u8 reg;

	bk_pr_debug("%s on:%d\n",__func__, flag_on);

	if(state->is_dummy)
		return;

	WriteI2C(client, 0xff, 6);
	ReadI2C(client, 0x70, &reg);
	if(flag_on) reg &= ~0x80;
	else		reg |=  0x80;
	WriteI2C(client, 0x70, reg);
}

#if 0 /* only for 9972 */
/**
 * control hvctr_sync for CVBS
 * comes from raa279972. It is disappeared on 9974!
 * @see R379[5] 1:Use H/V counter to calculate FS/FE/Line packet location.
 */
static void raa279972_mipitx_hvctr_sync(struct raa279972_state *state, int enable)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return;

	WriteI2C(client,0xFF,3);
	ReadI2C(client, 0x79, &bTemp);
	if(enable)	 bTemp |= 0x20;
	else		   bTemp &= ~0x20;
	WriteI2C(client,0x79,bTemp);
	WriteI2C(client,0xFF,0);
}
#endif

#if 0 //no one use it
/**
 * @see R673[4]
 */
STATIC void raa279974_mipitx_fifo_reset(struct raa279974_state *state, int flag_set)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy)
		return;

	WriteI2C(client, 0xFF, 6);
	ReadI2C(client, 0x73, &bTemp);
	if(flag_set)	bTemp |=  0x10;
	else			bTemp &= ~0x10;
	WriteI2C(client, 0x73, bTemp);
}
#endif

/**
 * update mipitx VC
 *
 * @see R674[7:0]
 * @see errata
 */
STATIC void raa279974_mipitx_vc(struct raa279974_state *state, int vc)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return;

	WriteI2C(client, 0xFF, 6);
	WriteI2C(client, 0x74, (u8)vc);
}

/**
 * PseudoFrame
 *
 * @see errata
 *
 * @see R676[5]=1; //Add 8bit header
 * @see R676[0]=1; //En PseudoFrame
 * @see R6A9[]R6AA[] = height * state->PseudoFrame
 */
STATIC int raa279974_set_pseudoframe(struct raa279974_state *state, int height)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	WriteI2C(client, 0xFF, 0x06);
	ReadI2C(client, 0x76, &tmp);
	if(state->PseudoFrame) {
		WriteI2C(client, 0x76, tmp | 0x21);
		WriteI2CW(client, 0xA9, height * state->PseudoFrame);
	}
	else {
		WriteI2C(client, 0x76, tmp & ~0x21);
	}
	return 0;
}

/**
 * R67D[7:4] TestPattern
 * @see errata
 */
 
/**
 * write TEST_PATTERN 
 *
 * @code
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=[]
 * @endcode
 */
STATIC int raa279974_mipitx_write_TEST_PATTERN(struct raa279974_state *state, u8 value)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	WriteI2C(client, 0xFF, 0x06);
	ReadI2C(client, 0x7D, &tmp);
	tmp &= 0x0F;
	tmp |= (value << 4);
	WriteI2C(client, 0x7D, tmp);

	return 0;
}

/**
 * check testpattern
 *
 * @return
 *	1:Yes, 0:No
 */
STATIC int raa279974_is_testpattern(struct raa279974_state *state, int chn, const char *func)
{
	struct i2c_client *client = state->client;
	u8 tmp;
	u8 page;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;

	ret = ReadI2C(client, 0xff, &page);
	if(ret) {
		bk_pr_err("%s broken I2C!\n",func);
		return 0;
	}
	WriteI2C(client, 0xFF, 0x06);
	ReadI2C(client, 0x7D, &tmp);
	switch(chn) {
	case 0: if(tmp & 0x80) ret = 1; break;
	case 1: if(tmp & 0x40) ret = 1; break;
	case 2: if(tmp & 0x20) ret = 1; break;
	case 3: if(tmp & 0x10) ret = 1; break;
	default: if(tmp & 0xF0) ret = 1; break;
	}
	WriteI2C(client, 0xff, page);

	if(ret)
		bk_pr_debug("%s ch%d has testpattern\n", func, chn);

	return ret;
}

/**
 * set testpattern
 *
 *  Enable TestPattern if VDLOSS or no 9971(state->cch[chn] != CCH_ENABLED). \n
 *  Disable if 9974 has a proper signal.                                     \n
 *
 *  If testpattern is removed, it needs CSI_RESET        \n
 *  If testpattern is enabled on ch2,ch3,ch4,            \n
 *    we need to toggle ch1 testpattern(only need once)  \n
 *
 *  @see raa279974_check_and_set_testpattern()
 */
STATIC int raa279974_set_testpattern(struct raa279974_state *state, int chn,
	int en, const char *func)
{
	struct i2c_client *client = state->client;
	u8 tmp;
	u8 page;

	if(state->is_dummy || state->debug == 0)
		return 0;

	bk_pr_info("%s ch%d %s testpattern\n", func, chn, en ? "En":"Clean");

	ReadI2C(client, 0xff, &page);
	WriteI2C(client, 0xFF, 0x06);
	ReadI2C(client, 0x7D, &tmp);
	if(en) {
		switch(chn) {
		case 0: tmp |= 0x80; break;
		case 1: tmp |= 0x40; break;
		case 2: tmp |= 0x20; break;
		case 3: tmp |= 0x10; break;
		default: tmp |= 0xF0; break;
		}
	}
	else {
		switch(chn) {
		case 0: tmp &= ~0x80; break;
		case 1: tmp &= ~0x40; break;
		case 2: tmp &= ~0x20; break;
		case 3: tmp &= ~0x10; break;
		default: tmp &= ~0xF0; break;
		}
	}
	WriteI2C(client, 0x7D, tmp);
	WriteI2C(client, 0xff, page);
	return 0;
}

#if 0
/* 
 * headache errata on testpattern
 * Please, use raa279974_check_and_set_testpattern() to make it easy
*/
STATIC int raa279974_set_safety_testpattern(struct raa279974_state *state, int chn,
	int en, const char *func) {
	int need_csi_reset = 0;
	int ret;
	int need_ch0_toggle = 0;
	
	if(en) {
		if(chn)
			need_ch0_toggle = 1;
	}
	else {
		need_csi_reset = 1;
	}
	raa279974_set_testpattern(state, chn, en, func);

	if(need_ch0_toggle) {
		ret = raa279974_is_testpattern(state, 0, func);
		if(ret==0) {
			raa279974_set_testpattern(state, chn, 1, __func__);
			raa279974_set_testpattern(state, chn, 0, __func__);
			need_csi_reset++;
		}
	}
	if(need_csi_reset) {
		raa279974_mipitx_csi_reset(state, 0);
		raa279974_mipitx_csi_reset(state, 1);
	}
	return 0;
}
#endif


/**
 * check and set/clear testpattern
 * 
 * @code
 * check ahl signal,
 * if fail, enable the testpattern
 * if success, remove the testpattern
 * @endcode
 */
STATIC void raa279974_check_and_set_testpattern(struct raa279974_state *state)
{
	int max_chn = 4; /* if you want to skip the unused channel, use get_max_channels(state); */
	int chn;
	int ret;
	int need_csi_reset = 0;
	int need_ch0_toggle = 0;

	if(state->is_dummy || state->debug == 0)
		return;

	for(chn= 0; chn < max_chn; chn++) {
		/* If you use "raa279974_ahl_has_signal_wo_C()" to ignore ColorLock,
			AHL camera with AHD register value, will generates lot of signal error on RCAR CSI2
		*/
		ret = raa279974_ahl_has_signal(state, chn);
		if(ret) {
			if(raa279974_is_testpattern(state, chn, __func__) == 0) {
				raa279974_set_testpattern(state, chn, 1, __func__);
				need_ch0_toggle |= (1 << chn);
			}
		}
		else {
			if(raa279974_is_testpattern(state, chn, __func__)) {
				raa279974_set_testpattern(state, chn, 0, __func__);
				/* when we remove the testpattern, we need a csi_reset */
				need_csi_reset++;
			}
		}
	}
	//Is it need to toggle CH0 ? For the buggy raa279974.
	//9974 Errta.
	//If we never enabled the CH0 TestPattern, other TestPattern does not generates VC.
	//So, cam-weston that requres all 4CHs, can not draw.
	if(need_ch0_toggle && (need_ch0_toggle & 0x01) == 0) {
		chn = 0;
		raa279974_set_testpattern(state, chn, 1, __func__);
		raa279974_set_testpattern(state, chn, 0, __func__);
		need_csi_reset++;
	}
	if(need_csi_reset) 
	{
		raa279974_mipitx_csi_reset(state, 0);
		raa279974_mipitx_csi_reset(state, 1);
	}
	return;
}


/**
 * enable testpattern on unused channel
 *
 * If we are using 2CH or 1CH, the AHL decoder of the unused channel was not 
 * initialized, and it generates the FIFO error on the used channels. \n
 * If we enable the testpattern on the unsued channel, 
 * we do not need to initialize whole AHL decoder(and 9971).
 */
STATIC int raa279974_enable_testpattern_for_unused_channel(struct raa279974_state *state)
{
	int chn;
	int need_csi_reset = 0;
	int need_ch0_toggle = 0;

	if(state->is_dummy || state->debug == 0)
		return 0;

	/* search all 4 channels */
	for(chn= 0; chn < 4; chn++) {
		if((state->vc & (1 << chn)) == 0) {
			/* Found the unused channel. Enable testpattern */
			raa279974_set_testpattern(state, chn, 1, __func__);
			need_ch0_toggle |= (1 << chn);
		}
	}
	if(need_ch0_toggle && (need_ch0_toggle & 0x01) == 0) {
		chn = 0;
		raa279974_set_testpattern(state, chn, 1, __func__);
		raa279974_set_testpattern(state, chn, 0, __func__);
		need_csi_reset++;
	}
	if(need_csi_reset) {
		raa279974_mipitx_csi_reset(state, 0);
		raa279974_mipitx_csi_reset(state, 1);
	}
	return 0;
}


/**
 * Read Current pic_height value 
 *
 * On Powerdwon, it reads 0x7FF  \n
 * On BT656, it becomes double.  \n

 * @see R694[2:0]R695[7:0] pic_height
 * @code
 * If 1080P, the MSB of doubled value, can not read.
 *  1080*2 = 2016 = 0x870 => 0x070 = 112(+-1).
 *  720*2 = 1440 = 0x5A0 => 0x5A0.
 * @endcode
 * @see Errta
 */
STATIC int raa279974_mipitx_pic_height(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u16 pic_height;
	u8 page;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xFF, &page);
	WriteI2C(client,0xFF,6);
	ReadI2CW(client, 0x94, &pic_height);
	WriteI2C(client,0xFF,page);

	return pic_height;
}

/**
 * read pic_height with double_clk option 
 *
 * on double_clk it read 1440 on 720P30 input
 */
STATIC int raa279974_mipitx_read_pic_height(struct raa279974_state *state)
{
	u16 pic_height;
	
	pic_height = raa279974_mipitx_pic_height(state);
	
	if(is_double_clk(state, 0)) {
		if(pic_height)
			pic_height /= 2;
	}
	return pic_height;
}


/**
 * wait MIPI_ON state
 *
 * Use PIC_HEIGHT R694[2:0]R695[7:0] that has 0x7FF on the failed MIPI_ON state.
 *
 * @param state
 * @param wait (1ms unit)
 * @return
 *   0:found signal\n
 *   1:failed\n
 * 
 * @see R694[7] mipi_on_sync was removed on 9974.
 * @see R69C[] WAIT_FRAME.  (R389[] on 9972)
 */
STATIC int raa279974_mipitx_wait_signal(struct raa279974_state *state, int wait)
{
	volatile int pic_height;
	int i;
	
	if(state->is_dummy)
		return 0;

	for(i=0; i < wait; i++) {
		pic_height = raa279974_mipitx_pic_height(state);
		if(pic_height != 0x7FF) {
			bk_pr_debug("%s %dms height:%d\n",__func__,i,pic_height);
			return 0;
		}
		usleep_range(1000,1100);
	}
	bk_pr_errxx("%s %dms FAILED\n",__func__,i);
	return 1;
}

/**
 * wait stable signal
 * 
 * with range(min~max)
 *
 * @param state
 * @param wait (1ms unit)
 * @param min
 * @param max
 * @return
 *   0:found signal\n
 *   1:failed\n
 *
 * @see raa279974_mipitx_wait_signal()
 */
STATIC int raa279974_mipitx_wait_signal_stable(struct raa279974_state *state, int wait, int min, int max)
{
	volatile int pic_height;
	int i;
	
	if(state->is_dummy)
		return 0;

	for(i=0; i < wait; i++) {
		pic_height = raa279974_mipitx_pic_height(state);
		pic_height &= 0x07FF;
		if(pic_height != 0x7FF) {
			if(pic_height >=  min
			&& pic_height <=  max) {
				bk_pr_debugxx("9974 PIC_HEIGHT=%d %dms\n", pic_height, i);
				return 0; /* founc */
			}
		}
		usleep_range(1000, 1100);
	}
	return 1; /* failed */
}



/**
 * wait signal until it has an exact target value.
 *
 * only for AFE.
 *
 * @param state
 * @param wait (1ms unit)
 * @param target
 * @return
 *   0:found signal\n
 *   1:failed\n
 */
STATIC int raa279974_mipitx_wait_signal_until_target(struct raa279974_state *state, int wait, int target)
{
	volatile u16 pic_height;
	int i;
	
	if(state->is_dummy)
		return 0;
		
	for(i=0; i < wait; i++) {
		pic_height = raa279974_mipitx_pic_height(state);
		if(pic_height == target) {
			bk_pr_debug("%s %dms height:%d\n",__func__,i,pic_height);
			return 0; /* success */
		}

		if(pic_height != 0x7FF)
			bk_pr_debug("%s %dms height:%d\n",__func__,i,pic_height);

		usleep_range(1000,1100);
	}
	/* timeover */
	return 1;
}

/**
 * read expected PIC_HEIGHT with wait(200ms).
 * 
 * @code
 *  ex:
 *	  debug_read_9972_mipi_tx [0] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [1] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [2] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [3] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [4] PIC_HEIGHT=18
 *	  debug_read_9972_mipi_tx [5] PIC_HEIGHT=1080
 *
 * If it is a MULTI_FORMAT, 
 *  it will report some strange values. See below
 *	  0x5A0(1440), 0x570(1392),
 *	  0x70(+0x800=2160), 0xA0(+0x800=2208)
 *  So, use 112~2160.
 * @endcode
 */
STATIC int raa279974_mipitx_wait_signal_print_video_size(struct raa279974_state *state)
{
	volatile u16 pic_height;
	u16 pic_height_min, pic_height_max;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;

	if(state->streaming == true) {
		bk_pr_info("%s Err on streaming.\n", __func__);
		return 0;
	}

	raa279974_mipitx_power(state, 1);

	/* wait---max 200ms */
	ret = raa279974_mipitx_wait_signal(state, 200);
	if(ret) {
		bk_pr_err("%s Err wait MIPI_ON\n",__func__);
		raa279974_mipitx_power(state, 0);
		return -1;
	}

	/* @see 9974_REV0_Errta */
	/*
		(1079~1081)*2 = 2158~2162	=> I will accept (2159~2161, 0x86F~0x871)
		(1079~1081)   = 1079~1081	=> I will accept (1080)
		(719~721)*2   = 1438~1442	=> I will accept (1439~1441, 0x59F~0x5A1)
		(719~721)	  = 719~721		=> I will accept (720)
	*/
	pic_height_min = pic_height_max = expected_picture_height(state, RAA279974_PORT_CSI2);
	pic_height_min--;
	pic_height_max++;
	if(is_double_clk(state, 0)) {
		pic_height_min *= 2; pic_height_min &= 0x7FF;
		pic_height_max *= 2; pic_height_max &= 0x7FF;
	}
	if(is_multi_format(state)) {
		pic_height_min = 112 - 1;
		pic_height_max = 1080*2 -1;
		pic_height_max &= 0x7FF;
	}
	/* wait---max 200ms */
	ret = raa279974_mipitx_wait_signal_stable(state, 200, pic_height_min, pic_height_max);
	pic_height = raa279974_mipitx_pic_height(state);
	if(ret) {
		bk_pr_err("%s Err read:%d\n", __func__, pic_height);
		raa279974_mipitx_power(state, 0);
		return -1;
	}

	if(is_double_clk(state, 0)) /* ? MULTI_FORMAT */
		bk_pr_debugxx("9974 PIC_HEIGHT=%d/2 8bit BUS\n", pic_height);
	else
		bk_pr_debugxx("9974 PIC_HEIGHT=%d\n", pic_height);

	raa279974_mipitx_power(state, 0);

	return 0;
}

#if 0
/**
 * wait pic_height until it has a proper value
 *
 * If it is a MULTI_FORMAT, 
 *  it will report some strange values. See below
 *	  0x5A0(1440), 0x570(1392),
 *	  0x70(+0x800=2160), 0xA0(+0x800=2208)
 *  So, use 112~2160.
 *  And do not use a return value.
 */
STATIC int raa279974_mipitx_wait_pic_height(struct raa279974_state *state, int wait)
{
	struct i2c_client *client = state->client;
	volatile u16 pic_height;
	u16 pic_height_min, pic_height_max;
	int i;
	u8 page;

	if(state->is_dummy)
		return 0;

	pic_height_min = pic_height_max = expected_picture_height(state, RAA279974_PORT_CSI2);
	pic_height_min--;
	pic_height_max++;
	if(is_double_clk(state, 0)) {
		pic_height_min *= 2; pic_height_min &= 0x7FF;
		pic_height_max *= 2; pic_height_max &= 0x7FF;
	}
	if(is_multi_format(state)) {
		pic_height_min = 112 - 1;
		pic_height_max = 1080*2 -1;
	}


	for(i=0; i < wait; i++) {
		pic_height = raa279974_mipitx_pic_height(state);
		pic_height &= 0x07FF;

		if(pic_height != 0x7FF) {
			if(pic_height > pic_height_min
			&& pic_height < pic_height_max)
				break;
		}

		usleep_range(1000, 1100);
	}


	if(is_double_clk(state, 0)) {
		bk_pr_debugxx("%s PIC_HEIGHT=%d/2 loop:%d on 8bit BUS\n", __func__, pic_height, i);
		pic_height >>= 1;
	}
	else {
		bk_pr_debugxx("%s PIC_HEIGHT=%d loop:%d\n", __func__, pic_height, i);
	}

	return pic_height;
}
#endif


#if 0
/**
 * stream on/off
 * @see errata
 *
 * r6c5[3] clock powerdown
 * r6c5[7..4] data powerdown
 */
STATIC int raa279974_mipitx_stream(struct raa279974_state *state, int enable)
{
	struct i2c_client *client = state->client;
	u8 page;
	volatile u8 rStatus;
	int ret;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xff, &page);
	WriteI2C(client, 0xff, 6);

	ReadI2C(client, 0xc5, &rStatus);
	if(enable) {
		rStatus &= ~0xF8;
	}
	else {
		rStatus |= 0xF8;
	}
	WriteI2C(client, 0xc5, rStatus);

	WriteI2C(client, 0xff, page);
	return 0;
}
#endif

/**
 * update_multi_format_input
 *
 * @param chn	channel number 0 to 3.
 *
 * @see with broadcast for each Channel.
 * @see R120[2:0]		  AHL_MODE   0:720P30_74 1:720P60 2:1080P30.
 * @see R1EA[4:0]R1EB[7:0] HLENGTH
 * @see R1EC[2:0]R1ED[7:0] VLENGTH
 * @see R1EE[2:0]R1EF[7:0] HDELAY	= HSync+HBPorch+x = 1080P30:236(192+44) others:300(260+40)
 * @see R1F0[2:0]R1F1[7:0] VDELAY	= VSync+VBPorch
 *
 *
 * @see R678[5]			MULTI_FORMAT
 * @see R6B8[3:0]		  GEN_FORMAT
 * @see 				0:720P60 5:720P30_74 7:1080P30 13:720P30_37M
 * @see ---CH0---
 * @see R670[3]			PROGRESSIVE
 * @see R671[4:0]R672[7:0] PIC_WIDTH
 * @see R680[7:0]R681[7:0] WordCount
 * @see R698[2:0]R699[7:0] FIFO_THRESHOLD 1080P30:360 others:240
 * @see R6AF[2:0]R6B0[7:0] VA_GEN
 * @see R6B1[7:0]		  EBLANK_GEN
 * @see R6B2[7:0]		  OBLANK_GEN
 * @see R6B3[3:0]R6B4[7:0] HTOTAL_GEN
 * @see R6B5[3:0]R6B6[7:0] HA_GEN
 * @see R6B7[6]			GEN_GENERIC Enable generic-video-format in pattern generator
 * @see ---CH1..CH3---
 * @see R6D0[4:0]R6D1[7:0] PIC_WIDTH
 * @see R6D2[7:0]R6D2[7:0] WordCount
 * @see R6D4[2:0]R6D5[7:0] FIFO_THRESHOLD 1080P30:360 others:240
 * @see R6D6[4]			PROGRESSIVE 
 * @see R6F6[3]			GEN_GENERIC
 * @see R6D6[2:0]R6D7[7:0] VA_GEN  
 * @see R6D8[7:0]		  EBLANK_GEN
 * @see R6D9[7:0]		  OBLANK_GEN
 * @see R6DA[3:0]R6DB[7:0] HTOTAL_GEN
 * @see R6DC[3:0]R6DD[7:0] HA_GEN
 */
STATIC int update_multi_format_input(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	struct v4l2_bt_timings *bt;
	u8 bTemp;
	int offset;

	if(state->is_dummy)
		return 0;

	if(chn >= 4) {
		bk_pr_err("%s Invalid chn:%d\n", __func__, chn);
		return 0;
	}

	bt = &state->m_timings[chn].bt;

	bk_pr_debug("%s ch:%d %dx%d",__func__, chn, bt->width,bt->height);

	WriteI2C(client, 0xff, chn+1); 
	ReadI2C(client, 0x20, &bTemp); 
	bTemp &= 0xFC;
	switch(state->vid_format[chn]) {
	case AHL_VIDEO_ID_1920X1080P30:
		bTemp |= 0x02;
		break;
	case AHL_VIDEO_ID_1280X720P30_74M:
		break;
	default: /* for 720P30_37,720P60 and 720P5994 */
		bTemp |= 0x01;
		break;
	}
	WriteI2C(client, 0x20, bTemp);

	WriteI2CW(client, 0xEA, bt->width);
	WriteI2CW(client, 0xEC, bt->height);
	if(bt->height == 1080)
		WriteI2CW(client, 0xEE, 236);
	else
		WriteI2CW(client, 0xEE, 300);
	WriteI2CW(client, 0xF0, bt->vsync + bt->vbackporch);

	WriteI2C(client, 0xff, 6);

	ReadI2C(client, 0x78, &bTemp);
	WriteI2C(client, 0x78, bTemp | 0x20); //En Multi

	switch(chn) {
	case 0:
		ReadI2C(client, 0x70, &bTemp);  
		WriteI2C(client, 0x70, bTemp | 0x08); //En PROGRESSIVE
		WriteI2CW(client, 0x71, bt->width);
		WriteI2CW(client, 0x80, bt->width >> 1); //WC
		if(bt->height == 1080)
			WriteI2CW(client, 0x98, 360);  //FIFO
		else if(state->vid_format[chn] == 0)
			WriteI2CW(client, 0x98, 280);
		else
			WriteI2CW(client, 0x98, 240);
		WriteI2CW(client, 0xAF, bt->height);
		WriteI2C(client,  0xB1, bt->vfrontporch + bt->vsync + bt->vbackporch);
		WriteI2C(client,  0xB2, bt->vfrontporch + bt->vsync + bt->vbackporch);
		WriteI2CW(client, 0xB3, bt->width + bt->hfrontporch + bt->hsync + bt->hbackporch);
		WriteI2CW(client, 0xB5, bt->width);
		ReadI2C(client, 0xB7, &bTemp);  
		WriteI2C(client, 0xB7, bTemp | 0x40); //En GEN_GENERIC 

		if(state->vid_format[chn]==0) {
			WriteI2C(client, 0xBE, 0x01);
			
			WriteI2C(client, 0xFF, 0x00);
			ReadI2C(client, 0x07, &bTemp); 
			bTemp &= ~0x03;
			WriteI2C(client, 0x07, bTemp | 0x01);
		}
		break;

	default: /* chn=[1..3] */
		offset = 0x10 * (chn-1);
		WriteI2CW(client, 0xD0+offset, bt->width);
		WriteI2CW(client, 0xD2+offset, bt->width >> 1);
		if(bt->height == 1080)
			WriteI2CW(client, 0xD4+offset, 360);
		else if(state->vid_format[chn] == 0)
			WriteI2CW(client, 0xD4+offset, 280);
		else
			WriteI2CW(client, 0xD4+offset, 240);
		WriteI2CW(client, 0xD6+offset, 0x1800 |  bt->height);
		WriteI2C(client,  0xD8+offset, bt->vfrontporch + bt->vsync + bt->vbackporch);
		WriteI2C(client,  0xD9+offset, bt->vfrontporch + bt->vsync + bt->vbackporch);
		WriteI2CW(client, 0xDA+offset, bt->width + bt->hfrontporch + bt->hsync + bt->hbackporch);
		WriteI2CW(client, 0xDC+offset, bt->width);

		if(state->vid_format[chn] == 0) {
			WriteI2C(client, 0xDE + offset, 0x01);

			WriteI2C(client, 0xFF, 0x00); 
			ReadI2C(client, 0x07, &bTemp); 
			bTemp &= ~(0x03 << (chn*2));
			WriteI2C(client, 0x07, bTemp | 0x01 << (chn*2));
		}
		break;
	}

	if(state->vid_format[RAA279974_PORT_CSI2] != state->vid_format[chn]
	&& state->vid_format[chn] == AHL_VIDEO_ID_1280X720P59_94) {
		/* download Reg_RAA279974_FscDTO_720p59 */
		WriteI2C(client, 0xff, chn+1);
		WriteI2C(client, 0x66,0xA9);
		WriteI2C(client, 0x67,0x09);
		WriteI2C(client, 0x68,0x07);
		WriteI2C(client, 0x69,0xE4);
		WriteI2C(client, 0xff, 0);
	}
	return 0;
}




/*
 * ----------Page7,8,9,A for CCH. PageE for CCH Broadcast.-----------
 *
 */

#if 0
/**
 * Set RemoteCC ID
 *
 * @param state
 * @param idx		   table index(0,1,2)
 * @param is16		  is 16bit index mode ? 1:Yes. 0:8bit
 * @param remote_id	 (7bit mode)	
 *
 *  RE00[]	  Remote AHL TX ID.
 *  RE01[]	  Alias ID that is used by Host to access the remote AHL Tx. ReadOnly.
 *
 *  RE02[]	  Slave1 ID that is used by Remote ALH TX.
 *  RE03[]	  Alias1 ID that is used by Host. ReadOnly.
 *
 *  RE04[]	  Slave2 ID that is used by Remote ALH TX.
 *  RE05[]	  Alias2 ID that is used by Host. ReadOnly.
 *
 *  RE06[1]	 CCH_SLV1_A16
 *  RE06[0]	 CCH_SLV2_A16
 *
 * for CH0 R700~R705.
 * for CH1 R800~R805.
 * for CH2 R900~R905.
 * for CH3 RA00~RA05.
 */
STATIC int raa279974_cch_set_RemoteClient_id(struct raa279974_state *state,
	int idx, u8 remote_id, int is16)
{
	struct i2c_client *client = state->client;
	u8 page;
	u8 temp;

	if(state->is_dummy)
		return 0;

	if(idx > 2)
		return -1;

	ReadI2C(client, 0xff, &page);
	
	WriteI2C(client, 0xff, 0x0E);
	WriteI2C(client, 0x00+idx*2, remote_id << 1);

	if(idx) {
		ReadI2C(client, 0x06, &temp);
		if(idx & 1) { /* for SLV1 */
			temp &= ~0x02;
			temp |= (is16 << 1);
		}
		else { /* for SLV2 */
			temp &= ~0x01;
			temp |= is16;
		} 
		WriteI2C(client, 0x06, temp);
	}

	WriteI2C(client, 0xff, page);
	return 0;
}
#endif

/**
 * start ControlChannel(CCH) with mail.
 *
 * @param cc	channel. 0..3
 * @return 0:Success
 *
 * @see page(replace x on below register) = 0x07+chn
 *
 * @see R7(+chn)0C[7:1] GpioType
 * @see   [7] 0: GPO mode, if 1:GPI mode
 * @see   [5] 0: GPO Register
 * @see   [4] 0: Level
 * @see   [3:2] 00:GPIO0
 * @see   [1] 1:logic one
 *
 * @see R7(+chn)0C[0]   Start GpioCmd
 *
 * @see R7(+chn)3A[3:0] Status of CCH Send Mail command
 * @see   [3] Busy 0:Idle, 1:Busy
 * @see   [2] CRC
 * @see   [1] Timeout. No ACK packet within Ack Window
 * @see   [0] Done. CRC and Timeout are valid only when Done==1.
 *
 * @code
 * For CCH Remote Device, we can use any un-used location.
 * Driver using below ALIAS_ID
 * 
 *	  9971 9135 OX01F or TC358748
 *	  ---- ---- -----------------
 * CH0: 10   20   30
 * CH1: 11   21   31
 * CH2: 12   22   32
 * CH3: 13   23   33
 *
 * use ALIAS_ID_XXX for WriteCC()
 * use I2C_ID_XXX   for ReadCC()
 * @endcode
 */
STATIC int raa279974_cch_start(struct raa279974_state *state, int chn)
{
	struct i2c_client *client = state->client;
	volatile u8 status;
	u8 page;
	int i;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xff, &page);
	
	WriteI2C(client, 0xFF, 0x07 + chn);
	for(i=0; i < 100; i++) {
		/* Send GPIO command for I2C-M mode */
		WriteI2C(client, 0x0C, 0x03);
		usleep_range(1000, 1100);
		ReadI2C(client, 0x3A, (u8 *)&status);
		if(status == 0x01)
			break;
	}
	if(i==100) {
		/* BKFYI use bk_pr_err() during development */
		bk_pr_errxx("%s ch%d Failed\n", __func__, chn);
		WriteI2C(client, 0xFF, page);		
		return -1;
	}
	if(i)
		bk_pr_debug("%s Warn ch%d GPIO retry:%d\n", __func__, chn, i);

	WriteI2C(client, 0xFF, page);
	return 0;
}

/**
 * Initialze ControlChannel(CCH)
 *
 * update state->cch[].
 * @code
 * Initialation
 * ------------
 * step1. set CCH config registers.
 * step2. set Remote_ID and ALIAS_ID at R400~R405.
 * step3. set GPO mode to init CCH.
 * step4. Read ReadOnly register to confirm the connection.
 * step5. Download the register value to initialize the remote device. 
 * @endcode
 *
 * @see R0F8[]   CCH clock   0x22:121.5MHz, 0x1E:108MHz
 * @see R417[]   Clear CCH counters.
 * @see R418[1]  DisVideoBlocking. 
 * @see   	1: Allows the CCH to issue traffic even when video is active
 * @see R41A[]   VBDELAYLO
 * @see R43A[3:0] Status of CCH Send Mail command
 * @see 	  [3] Busy 0:Idle, 1:Busy
 * @see 	  [2] CRC
 * @see 	  [1] Timeout. No ACK packet within Ack Window
 * @see 	  [0] Done. CRC and Timeout are valid only when Done==1.
 * @see R470[]   TRXCONF0
 * @see R472[]   TRXCONF2	0x07	[7:5]=000b FD Current. 0.625uA(default)
 * @see 					  [4:2]=001b Phase Detector current. 3.75uA.
 * @see 					  [1:0]=11b  Loop Filter. 1.5K.
 * @see R473[]   TRXCONF3	0xFE	[7:4]=1111b TX drive strength.
 * @see 					  [3]		 Reserved. RO.
 * @see 					  [2:0]=110b  Reserved for future use ???
 *
 *----------------------------------------------------
 * @see R047[7:4]   CCH_BROADCAST_MASK
 * @see R047[3:0]   I2CW_BROADCAST_CTRL
 *
 * @see R048[]	  Broadcast device ID. 0xE2.
 * @see R049[]	  Define the base address for AHL Alias ID
 * @see R04A[]	  Define the base address for Slave1 Alias ID
 * @see R04B[]	  Define the base address for Slave1 Alias ID
 *
 * @see RE00[]	  Slave ID of the remote AHL Transmitter
 * @see RE02[]	  Slave ID of the remote slave1 device
 * @see RE04[]	  Slave ID of the remote slave2 device
 * @see RE06[1]	 The remote slave1 device is using word address for I2C access
 * @see RE06[0]	 The remote slave2 device is using word address for I2C access
 *
 * @see RE18[5:4]   RETRY_NUM
 * @see RE18[3]	 ENABLE_RETRY
 * @see RE18[1]	 DIS_VIDEO_BLOCKING
 */
STATIC int raa279974_cch_init(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	u8 page;
	int chn;
	int max_chn = 4; /* if you want to skip the unused channel, use get_max_channels(state); */
	int ret;
	u8 temp;
	//u8 mask;
	u8 data[8];

	if(state->is_dummy)
		return 0;
	
	/* I checked it already */
	//if(state->cch[0] == CCH_DISABLED
	//&& state->cch[1] == CCH_DISABLED
	//&& state->cch[2] == CCH_DISABLED
	//&& state->cch[3] == CCH_DISABLED)
	//	return 0;
		
	bk_pr_debug("Initialize ControlChannel Registers\n");

	ReadI2C(client, 0xff, &page);

	/* turn on CC, and set value */
	WriteI2C(client, 0xFF, 0x00);
	WriteI2C(client, 0x47, 0xFF);					//Broadcast all & Set page E for all channel

	/* BKFYI: If you do not update, raa279974 use the default value.
	   default is R049:(0x40<<1), R04A:(0x44<<1), R04B:(0x48<<1).
	  So, SoC will read ACK on (0x40,0x41,0x42,0x43), (0x44,0x45,0x46,0x47), (0x48,0x49,0x4A,0x4B).
	  If SoC used this 0x40~0x4B I2C address for other I2C device, it will be conflited.
	  I think, we better use ALIAS_ID_xxxx that we can control, instead of fixed default.
	  If you want to minimize the reserved I2C address, assign 0x00 at R049,R04A,R04B.
	  It will reserve only 0x03 address.
	*/
	WriteI2C(client, 0x48, RAA279971_CHIP_ID << 1); //Broadcast addr for RAA279971. (0x71<<1)=0xE2
	WriteI2C(client, 0x49, ALIAS_ID_9971 << 1);	 	//AHL Base
	WriteI2C(client, 0x4A, ALIAS_ID_SIL9135 << 1);  //HDMI 
	WriteI2C(client, 0x4B, ALIAS_ID_OX01F << 1);	//ISP Base. 
													//Note: (ALIAS_ID_TC358748 == ALIAS_ID_OX01F)
	/* I think, user must know these are reserved by raa279974 */
	bk_pr_debug("slave0 ALIAS_ID 0x%02x~0x%02x\n", ALIAS_ID_9971, ALIAS_ID_9971+3);
	bk_pr_debug("slave1 ALIAS_ID 0x%02x~0x%02x\n", ALIAS_ID_SIL9135, ALIAS_ID_SIL9135+3);
	bk_pr_debug("slave2 ALIAS_ID 0x%02x~0x%02x\n", ALIAS_ID_OX01F, ALIAS_ID_OX01F+3);
#if 0 // BKFYI: If all 4ch has CCH, use 0x0E page for broadcadt.
		/* set slave addresses, main:71, slave1:HDMI, slave2:MIPI */
		WriteI2C(client, 0xFF, 0x0E);					// page E, ch all
		WriteI2C(client, 0x00, I2C_ID_9971 << 1);		// Set remote slave0, 8bit address:fixed
		WriteI2C(client, 0x02, I2C_ID_SIL9135 << 1);	// Set remote slave1 CID, 8bit address
		WriteI2C(client, 0x04, I2C_ID_OX01F << 1);		// Set remote slave2 CID, 16bit address
		WriteI2C(client, 0x06, 0x01);					// Set slave1=8bit, slave2=16bit
		ReadI2C(client, 0x18, &temp);
		WriteI2C(client, 0x18, temp | 0x3A);			//enable retry, count=4, disable VB
#endif
	for(chn=0; chn < max_chn; chn++) {
		if(state->cch[chn] == CCH_DISABLED)
			continue;
		WriteI2C(client, 0xFF, 7+chn);					// page E, ch all
		WriteI2C(client, 0x00, I2C_ID_9971 << 1);		// Set remote slave0, 8bit address:fixed
		WriteI2C(client, 0x02, I2C_ID_SIL9135 << 1);	// Set remote slave1 CID, 8bit address
		WriteI2C(client, 0x04, I2C_ID_OX01F << 1);		// Set remote slave2 CID, 16bit address
		WriteI2C(client, 0x06, 0x01);					// Set slave1=8bit, slave2=16bit
		ReadI2C(client, 0x18, &temp);
		WriteI2C(client, 0x18, temp | 0x3A);			//enable retry, count=4, disable VB
	}


	/* if HDMI mode, change slave2 as TC358748 */
	for(chn=0; chn < max_chn; chn++) {
		if(state->cch[chn] == CCH_DISABLED)
			continue;

		if(state->vid_source[chn] == 1) {
			WriteI2C(client, 0xFF, 7+chn);
			WriteI2C(client, 0x04, I2C_ID_TC358748 << 1);
		}
	}

	if(state->debug) {
		for(chn=0; chn < max_chn; chn++) {
		
			if(state->cch[chn] == CCH_DISABLED)
				continue;
		
			WriteI2C(client, 0xFF, 7+chn);
			ReadI2C(client, 0x00, &data[0]);
			ReadI2C(client, 0x01, &data[1]);
			ReadI2C(client, 0x02, &data[2]);
			ReadI2C(client, 0x03, &data[3]);
			ReadI2C(client, 0x04, &data[4]);
			ReadI2C(client, 0x05, &data[5]);
			ReadI2C(client, 0x06, &data[6]);
			ReadI2C(client, 0x18, &temp);
			bk_pr_debug("ch%d %02x|%02x %02x|%02x %02x|%02x %02x 0x18:%02x\n",
				chn, data[0],data[1],data[2],data[3],data[4],data[5],data[6], temp);
		}
	}

	for(chn=0; chn < max_chn; chn++) {
		if(state->cch[chn] == CCH_DISABLED)
			continue;
		/* skip CCH if it was AHD Camera */
		if(state->vid_source[chn] == 2) {
			state->cch[chn] = CCH_UNKNOWN;
			continue;
		}

		state->cch[chn] = CCH_ENABLED; /* Enable */
		ret = raa279974_cch_start(state, chn);
		if (ret) {
			bk_pr_err("%s cch_start Failed on ch%d\n", __func__,chn);
			state->cch[chn] = CCH_UNKNOWN; /* Failed. If you want, enable 9971 TestPattern */
		}
		else
			bk_pr_debug("%s cch_start OK on ch%d\n", __func__,chn);
	}

	WriteI2C(client, 0xFF, page);
	return 0;
}

/**
 * check status after WriteCC()
 *
 * @see R730[3:0]	WrStatus
 * @see 	  [3] Busy 0:Idle, 1:Busy
 * @see 	  [2] CRC
 * @see 	  [1] Timeout. No ACK packet within Ack Window
 * @see 	  [0] Done. CRC and Timeout are valid only when Done==1.
 *
 * @see R030[4]	  IRQ vectors for Channel 1. Set when I2C remote write fail.
 * @see R031[4]	  IRQ vectors for Channel 2. Set when I2C remote write fail.
 * @see R032[4]	  IRQ vectors for Channel 3. Set when I2C remote write fail.
 * @see R033[4]	  IRQ vectors for Channel 4. Set when I2C remote write fail.
 *
 * @see R717[3]	  ClrI2cwDrop
 * @see 	  Write 1 to this bit clear the drop counter for CCH I2c write.
 * @see R718[1]	  DisVideoBlocking
 * @see 	  0: CCH can only send traffic when the internal blocking signal is low.
 * @see 	  1: Allows the CCH to issue traffic when video is active
 */
STATIC int raa279974_cch_check_WrStatus(struct raa279974_state *state, int chn, u16 remote_alias_id)
{
	struct i2c_client *client = state->client;
	u8 page, bTemp;
	volatile u8 wStatus;
	int ret = 0;
	int fps, multi;

	if(state->is_dummy)
		return 0;

	ReadI2C(client, 0xff, &page);
	WriteI2C(client, 0xff, 0x07+chn);

	/* check vblank on, wait 17ms(16.67mS on 60Hz). */
	/* For 30Hz, wait 34mS(33.34ms on 30Hz) */
	ReadI2C(client, 0x18, &bTemp);
	if ((bTemp & 2) == 0) {
		fps = state->m_fi[chn].interval.denominator / state->m_fi[chn].interval.numerator;
		if(fps >= 59)		multi = 1; /* for 60 or 59.94fps */
		else if(fps < 30)	multi = 4; /* for 15fps */
		else				multi = 2; /* for 30fps */

		usleep_range(17000*multi, 17500*multi);
	}

	/* To check overflow, other can be checked by irq */
	ReadI2C(client, 0x30, &wStatus); 

	WriteI2C(client, 0xFF, 0x00);
	ReadI2C(client, 0x30+chn, &bTemp);  /* R011[0] on 9972 */

	if (bTemp & 0x10) {
		/* clear error for retry */
		WriteI2C(client, 0x30+chn, bTemp & 0x10); 

		bk_pr_debug("WriteCC IRQ Err. (%02x) wStatus:0x%x", 
			remote_alias_id << 1, wStatus);
		ret = -1;
	}
#if 0 // See 9972.  R730[7] is removed, but still it has R717[3].
	//else if (wStatus & 0x80) {   /* FIFO overflow error */
	//	bk_pr_debug("WriteCC FIFO Err. (%02x) Status:0x%x\n",
	//		remote_alias_id << 1, wStatus);
	//	WriteI2C(client, 0xff, 0x07+chn);
	//	ReadI2C(client, 0x17, &bTemp);
	//	/* clear FIFO overflow error */
	//	WriteI2C(client, 0x17, bTemp | 0x08);
	//	ret = -1;
	//}
#endif
	else {
		/* just double-confirm */   
		if((wStatus & 0x01) == 0x00)
			bk_pr_debug("%s Warn Done bit\n", __func__);
		else {
			if(wStatus & 0x02)
				bk_pr_debug("%s Warn Timeout bit\n", __func__);
			if(wStatus & 0x04)
				bk_pr_debug("%s Warn CRC bit\n", __func__);
			if(wStatus & 0x08)
				bk_pr_debug("%s Warn Busy bit\n", __func__);
		}
	}
	WriteI2C(client, 0xff, page);
	return ret;
}



/*
 * ----------For OX01F client----------------------------------------
 */
/**
 * read OX01F id
 *
 * @param state
 * @param chn
 * @param info_msg
 * @return
 *	0:success, other:failed
 */
STATIC int raa279974_OX01F_read_id(struct raa279974_state *state, int chn, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	/* ISP mode only */
	if(state->vid_source[chn] ==1) {
		bk_pr_err("%s ch%d Err OX01F support on ISP mode\n",__func__,chn);
		return -1;
	}

	ret = _ReadCC(state, chn, I2C_ID_OX01F, 0x0000,2, data,2);
	if(ret == 0) {
		if(info_msg)
			bk_pr_info("Connect OX01 ch%d (%02x|%02x) SW Version %02X%02X\n",
				chn, I2C_ID_OX01F, ALIAS_ID_OX01F+chn, data[0],data[1]);
		else				
			bk_pr_debug("Connect OX01 ch%d (%02x|%02x) SW Version %02X%02X\n",
				chn, I2C_ID_OX01F, ALIAS_ID_OX01F+chn, data[0],data[1]);
	}
	else
		bk_pr_err("Link OX01 ch%d (%02x|%02x) Failed!\n", 
			chn, I2C_ID_OX01F, ALIAS_ID_OX01F+chn);

	return 0;
}

/*
 * ----------For SIL9135 client--------------------------------------
 */

/**
 * read SIL9135 ID 
 *
 * @param state
 * @param chn
 * @param info_msg
 * @return
 *	0:success, other:failed
 */
STATIC int raa279974_SIL9135_read_id(struct raa279974_state *state, int chn, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	/* HDMI mode only */
	if(state->vid_source[chn] == 0) {
		bk_pr_err("%s ch%d Err SIL9135 support in HDMI mode\n",__func__, chn);
		return -1;
	}

	ret = _ReadCC(state, chn, I2C_ID_SIL9135, 0x02,1, data,2);
	if((ret==0) && data[1]==0x91 && data[0]==0x35) {
		if(info_msg) 
			bk_pr_info("Connect 9135 ch%d (%02x|%02x) ID:%02X%02X\n", 
				chn, I2C_ID_SIL9135, ALIAS_ID_SIL9135+chn, data[1], data[0]);
		else
			bk_pr_debug("Connect 9135 ch%d (%02x|%02x) ID:%02X%02X\n", 
				chn, I2C_ID_SIL9135, ALIAS_ID_SIL9135+chn, data[1], data[0]);
	}
	else
		bk_pr_err("Link 9135 ch%d (%02x|%02x) Failed!\n",
			chn, I2C_ID_SIL9135, ALIAS_ID_SIL9135+chn);

	return 0;
}

/**
 * wait SIL9135 INPUT video
 *
 * @param state
 * @param wait (1ms unit)
 * @param chn
 * @return
 *	0:success, other:failed
 */
STATIC int raa279974_SIL9135_wait(struct raa279974_state *state, int wait, int chn)
{
	u8 State;
	u16 target_height;
	u16 vActive;
	int i;

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	if(state->vid_source[chn]==0)
		return 0;

	if(state->vid_format[chn] == 2)
		target_height = 1080 - 4;
	else
		target_height = 720 - 2;

	ReadCC(state, chn, I2C_ID_SIL9135, 0x06, &State);
	if((State & 0x03) != 0x03) {
		bk_pr_err("%s ch%d Err State:0x%x\n",__func__, chn, State);
		return -1;
	}

	for(i=0; i < wait; i++) {
		ReadCC_12LE(state, chn, I2C_ID_SIL9135, 0x50, &vActive);
		vActive &= 0x1FFF;

		if(vActive > target_height)
			break;

		//bk_pr_debug("%s i:%d vActive:%d\n",__func__, i, vActive);

		usleep_range(1000, 1100);

	}
	if(i == wait) {
		ReadCC(state, chn, I2C_ID_SIL9135, 0x06, &State);
		bk_pr_err("%s ch%d Err vActive:%d State:0x%x\n",__func__, chn, vActive, State);
		return -1;
	}

	bk_pr_debug("%s ch%d END i:%d vActive:%d\n",__func__, chn, i, vActive);
	return 0; 
}

/**
 * read and print ALIAS_ID_SIL9135 video format.
 *
 * @param state
 * @param chn
 * @return
 *	0:success other:failed
 *
 * @code
 * ex:  SIL9135 Input 1920x1080 74MHz
 *	  -> 8bit_mode vdclk:148MHz
 * @endcode
 */
STATIC int raa279974_SIL9135_read_video_size(struct raa279974_state *state, int chn)
{
	u8 data[2];
	u16 pix, hActive, vActive;
	u32 pclk;
	u8 input_clk_rep;
	u8 x2_clk;

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	if(state->vid_source[chn]==0)
		return 0;

	ReadCC(state, chn, I2C_ID_SIL9135, 0x06, &data[0]);
	if((data[0] & 0x13) != 0x13) {
		bk_pr_debugxx("%s Err %s %s %s\n",__func__,
			(data[0] & 0x01) ? "":"DE",
			(data[0] & 0x02) ? "":"CLK",
			(data[0] & 0x10) ? "":"PCLK" );
		return 1;
	}

	ReadCC_12LE(state, chn, I2C_ID_SIL9135, 0x4E, &hActive);
	hActive &= 0x1FFF;

	ReadCC_12LE(state, chn, I2C_ID_SIL9135, 0x50, &vActive);
	vActive &= 0x1FFF;

	pclk=  27*2048;
	ReadCC_12LE(state, chn, I2C_ID_SIL9135, 0x6E, &pix);
	pix &= 0x0FFF;
	pclk /= pix;
		
	ReadCC(state, chn, I2C_ID_SIL9135, 0x08, &data[0]);
	input_clk_rep = (data[0] & 0x30) >> 4;
	if(input_clk_rep == 2)
		bk_pr_err("Invalid input_clk_rep 2");
	if(input_clk_rep == 3)
		bk_pr_err("Invalid input_clk_rep 3");

	if(input_clk_rep == 1)
		pclk >>= 1;

	ReadCC(state, chn, I2C_ID_SIL9135, 0x81, &data[0]);
	x2_clk = data[0] & 0x02 ? 1:0;

	if((input_clk_rep == 1) && x2_clk)
		bk_pr_debugxx("SIL9135 ch%d Input %dx%d %d*2MHz 8bit\n", chn, hActive, vActive, pclk);
	else
		bk_pr_debugxx("SIL9135 ch%d Input %dx%d %dMHz\n", chn, hActive, vActive, pclk);

	//assume YUV422 output

	return 0; 
}

/*
 * ----------For TC358748 client-------------------------------------
 */
/**
 * read TC358748 ID 
 *
 * @param state
 * @param chn
 * @param info_msg
 * @return
 *	0:success, other:failed
 */
STATIC int raa279974_TC358748_read_id(struct raa279974_state *state, int chn, int info_msg)
{
	u8 data[2];
	int ret;

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	if(state->vid_source[chn] == 0 || state->vid_media[chn] != 2) {
		bk_pr_err("%s ch%d Err TC358748 support in HDMI+MIPIRX mode\n",__func__, chn);
		return -1;
	}

	ret = _ReadCC(state, chn, I2C_ID_TC358748, (u16)0x0000,2, data,2);
	if(ret)
		ret = _ReadCC(state, chn, I2C_ID_TC358748, (u16)0x0000,2, data,2);
	if(ret) {
		/* BKFYI: If SIL9135 does not have HDMI, we can not read TC3587. */
		/* because, TC3587 uses VDCLK */
		bk_pr_err("Link 3587 ch%d (%02x|%02x) Failed!\n", 
			chn, I2C_ID_TC358748, ALIAS_ID_TC358748+chn);
		return -2;
	}
	if(data[0] != 0x44 || data[1] != 0x01) { 
		bk_pr_err("Link 3587 ch%d (%02x|%02x) Failed! Invalid ID:%02X%02X\n",
			chn, I2C_ID_TC358748, ALIAS_ID_TC358748+chn, data[0], data[1]);
		return -3;
	}

	if(info_msg) 
		bk_pr_info("Connect 3587 ch%d (%02x|%02x) ID:%02X%02X\n", 
			chn, I2C_ID_TC358748, ALIAS_ID_TC358748+chn, data[0], data[1]);
	else
		bk_pr_debug("Connect 3587 ch%d (%02x|%02x) ID:%02X%02X\n", 
			chn, I2C_ID_TC358748, ALIAS_ID_TC358748+chn, data[0], data[1]);

	return 0;
}


/*
 * ----------For 9971 client ----------------------------------------
 */
 
/**
 * Read 9971 ID.
 *
 * update state->cch[]=CCH_UNKNOWN if failed.
 *
 * @param state
 * @param info_msg
 * @param chn
 *
 * @see R000[]  ID
 * @see  R001[]  Rev 
 */
STATIC int raa279971_read_id(struct raa279974_state *state, int info_msg, int chn)
{
	u8 data[2];
	int ret;

	if(state->is_dummy || state->debug == 0)
		return 0;
	if(state->cch[chn] != CCH_ENABLED)
		return 0;

	ret = _ReadCC(state, chn, I2C_ID_9971, 0x00,1, data, 2);
	if(ret) {
		bk_pr_err("Link 9971 ch%d (%02x|%02x) Failed!\n", 
			chn, I2C_ID_9971, ALIAS_ID_9971+chn);
		state->cch[chn] = CCH_UNKNOWN; /* disable */
		return 1;
	}
	if(data[0] != RAA279971_CHIP_ID) {
		bk_pr_err("Link 9971 ch%d (%02x|%02x) Failed!\n", 
			chn, I2C_ID_9971, ALIAS_ID_9971+chn);
		state->cch[chn] = CCH_UNKNOWN; /* disable */
		return 2;
	}
	
	if(info_msg)
		pr_info("Connect 9971 ch%d (%02x|%02x) ID:%02X Rev:%02X\n",
			chn, I2C_ID_9971, ALIAS_ID_9971+chn, data[0], data[1]);
	else
		bk_pr_debug("Connect 9971 ch%d (%02x|%02x) ID:%02X Rev:%02X\n",
			chn, I2C_ID_9971, ALIAS_ID_9971+chn, data[0], data[1]);

	return 0;
}

/**
 * Read all 4channel 9971 ID.
 *
 * to update state->cch[chn] value
 */
STATIC int raa279971_read_id_all(struct raa279974_state *state, int info_msg)
{
	int chn;
	int max_chn = 4; /* if you want to skip the unused channel, use get_max_channels(state); */
	int ret;
	
	if(state->is_dummy || state->debug == 0)
		return 0;

	ret = 0;
	for(chn=0; chn < max_chn; chn++) {
		/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
		if(state->cch[chn] != CCH_ENABLED)
			continue;

		ret |= raa279971_read_id(state, info_msg, chn);
	}
	return ret;
}



/**
 * wait 9971 with VDLoss
 *
 * @see 9971 R016[0] VDLoss
 */
STATIC int raa279971_wait_signal(struct raa279974_state *state, int wait, int chn)
{
	int i;
	volatile u8 status;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	WriteCC(state, chn, ALIAS_ID_9971, 0xff, 0x00);
	for(i = 0; i < wait; i++) {
		ReadCC(state, chn, I2C_ID_9971, 0x16, (u8 *)&status);
		if ((status & 0x01)==0) {
			bk_pr_debug("%s ch%d i:%d OK\n", __func__, chn, i);
			return 0;
		}
		/* wait max 1Sec */
		usleep_range(1000*10, 1100*10);
	}
	/* use bk_pr_debug() and caller will take care */
	bk_pr_debug("%s ch%d VDLOSS (%02X|%02X) R016 = 0x%02x\n",
		__func__, chn,
			(I2C_ID_9971+chn), (ALIAS_ID_9971+chn), status);

	return 1;
}

/**
 * Reset mipi_rx on 9971
 *
 * After it, needs raa279971_mipirx_wait()
 *
 * @see R063[0] MIPI RX RESETB
 *
 */
STATIC int raa279971_reset_mipirx(struct raa279974_state *state, int chn)
{
	u8 bTemp;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	WriteCC(state, chn, ALIAS_ID_9971, 0xff, 0x00);
	ReadCC(state, chn, I2C_ID_9971, 0x63, &bTemp); 
	/* MIPI RX RESETB */
	WriteCC(state, chn, ALIAS_ID_9971, 0x63, bTemp & ~0x01); /* 0x62 */
	WriteCC(state, chn, ALIAS_ID_9971, 0x63, bTemp |  0x01); /* 0x63 */

	return 0;
}

/**
 * set 9971 testpattern
 *
 *  Enable TestPattern if VDLOSS or state->cch[chn] != CCH_ENABLED.
 *  Disable if 9971 has a proper signal.
 *
 * use XTAL
 * If 9971 does not have VDCLK, we have to use XTAL.
 * If use XTAL on 1080P30 real video, it has a noise!.
 *
 * @see R088[7]   1:Enable TestPattern.
 * @see R088[3:0] Generic format 
 * @see R089[3:0] Internal TestPattern
 */
STATIC int raa279971_set_testpattern(struct raa279974_state *state, int chn, int en)
{
	u8 bTemp;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	bk_pr_info("%s ch%d %s 9971 TestPattern\n", __func__, chn, en ? "Enable":"Clean");

	if(en==0) {
		ReadCC(state, chn, I2C_ID_9971, 0x88, &bTemp);
		WriteCC(state, chn, ALIAS_ID_9971, 0x88, bTemp & 0x7F);
		return 0;
	}

	if(state->vid_format[chn] == 0)
		WriteCC_array(state, chn, Reg_RAA279971_XTAL_37M);
	else
		WriteCC_array(state, chn, Reg_RAA279971_XTAL_74M);

	ReadCC(state, chn, I2C_ID_9971, 0x88, &bTemp);
	bTemp &= 0xF0;
	switch(state->vid_format[chn]) {
	case 0:  bTemp |= 0x83; break; //720P30_37
	case 1:  bTemp |= 0x80; break; //720P60
	case 2:  bTemp |= 0x82; break; //1080P30
	case 3:  bTemp |= 0x80; break; //720P59.94
	case 4:  bTemp |= 0x81; break; //720P30_74
	default: bTemp |= 0x83; break; //720P30_37
	}
	WriteCC(state, chn, ALIAS_ID_9971, 0x88, bTemp);

	/* use different test pattern for each channel */
	ReadCC(state, chn, I2C_ID_9971, 0x89, &bTemp);
	bTemp &= 0xF0;
	switch(chn) {
	case 0: bTemp |= 0x01; break; /* white black */
	case 1: bTemp |= 0x02; break; /* Ramp Step1 */
	case 2: bTemp |= 0x05; break; /* Color Bar */
	case 3:
	default:			   break; /* Moving */
	}
	WriteCC(state, chn, ALIAS_ID_9971, 0x89, bTemp);

	return 0;
}


/**
 * Is testpattern enabled ?
 *
 * @see R088[7] En TestPattern
 */
STATIC int raa279971_is_testpattern(struct raa279974_state *state, int chn)
{
	u8 bTemp;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	ReadCC(state, chn, I2C_ID_9971, 0x88, &bTemp);
	if(bTemp & 0x80)
		return 1;
	return 0;
} 

/**
 * wait 9971 mipirx state
 *
 * @see R08C[]R08D[] pic_height
 */
STATIC int raa279971_mipirx_wait(struct raa279974_state *state, int wait, int chn)
{
	volatile u16 height;
	int i;
	u16 target_height;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED)
		return 0;

	if(state->vid_format[chn] == 2)
		target_height = 1080 - 4;
	else
		target_height = 720 - 2;

	WriteCC(state, chn, ALIAS_ID_9971, 0xff, 0x00);
	for(i=0; i < wait; i++) {
		ReadCCW(state, chn, I2C_ID_9971, 0x8C, (u16 *)&height);
		
		if(height > target_height)
			break;

		//bk_pr_debug("%s ch%d i:%d height:%d\n",__func__, chn, i, height);

		usleep_range(1000, 1100); /* 1ms * 200 */
	}
	if(i == wait) {
		bk_pr_err("%s ch%d Err height:%d\n",__func__, chn, height);
		return -1;
	}

	bk_pr_debug("%s ch%d i:%d height:%d\n",__func__, chn, i, height);
	return 0;
}

/**
 * read and print 9971 WordCount and pic_height on mipirx
 *
 * because we can not read the resolution on TC358748
 * 
 * @see R6A[]R6B[] WordCount
 * @see R8C[]R8D[] pic_height
 */
STATIC void raa279971_mipirx_read_video_size(struct raa279974_state *state, int chn)
{
	u16 WordCount;
	u16 pic_height;

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return;

	if(state->vid_source[chn] == 0
	|| state->vid_media[chn] != 2)
		return;

	ReadCCW(state, chn, I2C_ID_9971, 0x6A, &WordCount);
	ReadCCW(state, chn, I2C_ID_9971, 0x8C, &pic_height);
	bk_pr_debugxx("9971 MIPIRX ch%d WC:%d pic_height:%d\n", chn, WordCount, pic_height);

	return;
}


/**
 * remove 9971 testpattern 
 *
 * recover PLL
 * download TC358748_xxx if it was MIPIRX
 * because, if SIL9135 do not have Video, TC3587 can not be initialized.
 */
STATIC int raa279971_remove_testpattern(struct raa279974_state *state, int chn)
{
	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	bk_pr_info("%s ch%d Remove 9971 TestPattern\n", __func__, chn);

	if(state->vid_source[chn]==0) {
		if(state->vid_media[chn] == 2)
			WriteCC_array(state, chn, Reg_RAA279971_VDCLK_ISP_MIPIRX);
		else
			WriteCC_array(state, chn, Reg_RAA279971_VDCLK_ISP_BT656);
	}
	else {
		if(state->vid_media[chn] == 2) {
			WriteCC_array(state, chn, Reg_RAA279971_VDCLK_HDMI_MIPIRX);
			
			switch(state->vid_format[chn]) {
			case AHL_VIDEO_ID_1280X720P30_37M:
				WriteCC_multi_array(state, chn, TC358748_720p30_37M);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_37M);
				break;
			case AHL_VIDEO_ID_1280X720P60:
				WriteCC_multi_array(state, chn, TC358748_720p60);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			case AHL_VIDEO_ID_1920X1080P30:
				WriteCC_multi_array(state, chn, TC358748_1080p30);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_1080P30);
				break;
			case AHL_VIDEO_ID_1280X720P30_74M: 
				WriteCC_multi_array(state, chn, TC358748_720p30_74M);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_74M);
				break;
			case AHL_VIDEO_ID_1280X720P59_94:
			default:
				WriteCC_multi_array(state, chn, TC358748_720p60);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			}
			raa279971_reset_mipirx(state, chn);
			raa279971_mipirx_wait(state, 200, chn);
			raa279971_mipirx_read_video_size(state, chn);
		}
		else {
			WriteCC_array(state, chn, Reg_RAA279971_VDCLK_HDMI_BT656);
		}
	}

	raa279971_set_testpattern(state, chn, 0);

	return 0;
}

/**
 * \brief read video info from raa279971.
 *
 * @see R016[0] VDLoss
 * @see R0A0[]0A1[] hTotal
 * @see R0A4[]0A5[] hActive
 * @see R0A6[]0A7[] vTotal
 * @see R0A8[]..R0AB[] v27
 * @see R0AC[]0AD[] vActive
 *
 * @code
 * dclk = hTotal * vTotal * 27 / v27;
 * vFreq = 27000000 / v27;
 * @endcode
*/
STATIC int raa279971_get_video_info(struct raa279974_state *state, int chn, 
	u16 *hTotal, u16 *vTotal,
	u16 *hActive, u16 *vActive,
	u32 *vFreq, u32 *dclk)
{
	u32 v27;
	u8 bTemp;
	u16 HTotal, VTotal;

	if(chn > RAA279974_PORT3_AHL)
		return 1; 
	if(state->cch[chn] != CCH_ENABLED)
		return 2;
		
	ReadCC(state, chn, I2C_ID_9971, 0x16, &bTemp);
	if(bTemp & 0x01) {
		bk_pr_debug("%s ch%d Err VDLOSS\n",__func__, chn);
		return 3;
	}
	
	ReadCCW (state, chn, I2C_ID_9971, 0xA0, &HTotal);
	ReadCCW( state, chn, I2C_ID_9971, 0xA4, hActive);
	ReadCCW( state, chn, I2C_ID_9971, 0xA6, &VTotal);
	ReadCCDW(state, chn, I2C_ID_9971, 0xA8, &v27);
	ReadCCW( state, chn, I2C_ID_9971, 0xAC, vActive);

	*hTotal = HTotal;
	*vTotal = VTotal;
	*vFreq = 27000000 / v27;
	*dclk = HTotal * VTotal * 27 / v27;

	return 0;
}

/**
 * read and print I2C_ID_9971 input video format.
 *
 * prarm state
 * @param chn
 * @return
 *	0:success other:failed
 *
 * @code
 * ex:  9971 3840x1080@30 148MHz total:4400x1125
 *	  was  1920x1080@30 74MHz total:2200x1125
 *
 * 9971 ch0 1280x720@30 37MHz total:1650x750 8bit BUS
 * 9971 ch1 1280x720@30 37MHz total:1650x750 8bit BUS
 * 9971 ch2 1280x720@30 37MHz total:1650x750 8bit BUS
 * 9971 ch3 1280x720@30 37MHz total:1650x750 8bit BUS
 * @endcode
 */
STATIC int raa279971_read_video_size(struct raa279974_state *state, int chn)
{
	u16 hActive, vActive;
	u16 hTotal, vTotal;
	u32 dclk, vFreq; //, v27;
	int ret;
	
	if(chn > RAA279974_PORT3_AHL)
		return 0; 

	/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
	if(state->is_dummy || state->cch[chn] != CCH_ENABLED || state->debug == 0)
		return 0;

	ret = raa279971_get_video_info(state, chn,
		&hTotal, &vTotal, &hActive, &vActive, &vFreq, &dclk);
	if(ret) {
		bk_pr_debug("%s Err\n", __func__);
		return 0;
	}
	
	if(is_double_clk(state, chn))
		bk_pr_debugxx("9971 ch%d %dx%d@%d %dMHz total:%dx%d on 8bit BUS\n",
			chn, hActive/2, vActive, vFreq, dclk/2, hTotal/2, vTotal);
	else
		bk_pr_debugxx("9971 ch%d %dx%d@%d %dMHz total:%dx%d\n", 
			chn, hActive, vActive, vFreq, dclk, hTotal, vTotal);
	return 0;
}

/**
 * get vid_format index
 *
 * @code
 * related command
 *  v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
 * @endcode
 */
STATIC int raa279971_get_video_index(struct raa279974_state *state, int chn)
{
	u16 hActive, vActive, hTotal, vTotal;
	u32 vFreq, dclk;
	int ret;

	if(state->is_dummy || state->cch[chn] != CCH_ENABLED) {
		if(state->vid_format[chn] > AHL_VIDEO_ID_1280X720P30_74M) {
			bk_pr_err("%s Invalid state->vid_format[%d]=%d\n",
				__func__,chn, state->vid_format[chn]);
			return AHL_VIDEO_ID_1280X720P30_37M;
		}
		return state->vid_format[chn];
	}

	ret = raa279971_get_video_info(state, chn,
		&hTotal, &vTotal, &hActive, &vActive, &vFreq, &dclk);
	if(ret) {
		/* somethong wrong. Pls use bk_pr_err() */
		bk_pr_err("%s Err\n", __func__); 
		return state->vid_format[chn];
	}

	if(is_double_clk(state, chn)) {
		hTotal >>= 1;
		hActive >>= 1;
		bk_pr_debugxx("9971 ch%d %dx%d@%d 8bit BUS hTotal:%d\n",
			chn, hActive, vActive, vFreq, hTotal);
	}
	else {
		bk_pr_debugxx("9971 ch%d %dx%d@%d hTotal:%d\n", chn, hActive, vActive, vFreq, hTotal);
	}

	if(vActive == 1080)
		return AHL_VIDEO_ID_1920X1080P30;

	if(vFreq == 30) {
		/* 1760 is for fporch on 720P30_74M. 1650 is for hToal on 720P30_37M */
		if(hTotal > 1760) 
			return AHL_VIDEO_ID_1280X720P30_74M;
		else
			return AHL_VIDEO_ID_1280X720P30_37M;
	}
	if(vFreq == 59)
		return AHL_VIDEO_ID_1280X720P59_94;

	return AHL_VIDEO_ID_1280X720P60;
}


/*
 * ----------For TW8842 Panel ---------------------------------------
 */

/*
 * TW8842 I2C is not connected with SoC on AHL_RAA279974_R10 board.
 * (It is connected only with MCU)  
 * We can not use TW8842, but if you modify I2C for TW8842, 
 * use below code. I was validated on RAA279972.
 */
#ifdef SUPPORT_8842
/**
 * check raa288842 panel controller chip id.
 *
 * If failed, set state->panel=0
 */
STATIC int tw8842_read_id(struct raa279974_state *state, int info_msg)
{
	struct i2c_client *client = state->client;
	u8 bTemp;
	int ret;

	if(state->is_dummy || state->panel == 0)
		return 0;

	ret = WriteClientI2C(client, I2C_ID_8842, 0xFF, 0x00);
	if(ret) {
		bk_pr_err("%s Err WriteClientI2C (%02X)\n",__func__, I2C_ID_8842 << 1);
		state->panel = 0; /* disable */
		bk_pr_info("%s disable Panel\n",__func__);
		return 1;
	}

	ReadClientI2C(client, I2C_ID_8842, 0x00, &bTemp);
	if(bTemp != RAA278842_CHIP_ID) {
		bk_pr_err("%s Err Invalid Panel Chip Id 0x%x->0x%x\n",
			__func__, RAA278842_CHIP_ID, bTemp);
		state->panel = 0; /* disable */
		bk_pr_info("%s disable Panel\n",__func__);
		return 2;
	}
	ReadClientI2C(client, I2C_ID_8842, 0x01, &bTemp);
	if(info_msg)
		bk_pr_info("Connect 8842 (%02x) ID:%02X Rev:%02X\n",
			I2C_ID_8842 << 1, RAA278842_CHIP_ID, bTemp);
	else					
		bk_pr_debug("Connect 8842 (%02x) ID:%02X Rev:%02X\n",
			I2C_ID_8842 << 1, RAA278842_CHIP_ID, bTemp);

	return 0;
}

/**
 * Init 8842 Panel Controller
 *
 *  panel = <1080>;	 //0:disable, 720 or 1080
 *  vid.format = <0>;   //0:720P30 1:720P60 2:1080P30 3:720P59
 */
STATIC void tw8842_init(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	int resolution;
	int vfreq;
	int pclk;

	if(state->is_dummy || state->panel == 0)
		return;

	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M: resolution = 720;  vfreq = 30; pclk=37; break;
	case AHL_VIDEO_ID_1280X720P60:     resolution = 720;  vfreq = 60; pclk=74; break; 
	case AHL_VIDEO_ID_1920X1080P30:    resolution = 1080; vfreq = 30; pclk=74; break; 
	case AHL_VIDEO_ID_1280X720P59_94:  resolution = 720;  vfreq = 59; pclk=74; break; 
	case AHL_VIDEO_ID_1280X720P30_74M: resolution = 720;  vfreq = 30; pclk=74; break; 
	default:
		bk_pr_err("%s Err unknown vid_format:%d\n",__func__,state->vid_format[0]);
		return;
	}

	pr_debug("Init RAA278842 panel:%d video:%d@%dHz\n",
		state->panel, resolution, vfreq);

	WriteClientI2C_array(client, Reg_RAA278842_Init_default);
	if(resolution == 1080)
		WriteClientI2C_array(client, Reg_RAA278842_Init_1080Video);

	if(state->panel == 1080) {
		WriteClientI2C_array(client, Reg_RAA278842_1080Panel_default);
		if(resolution == 1080)
			WriteClientI2C_array(client, Reg_RAA278842_1080Panel_1080Video);
	}
	else {
		if(resolution == 1080) {
			bk_pr_debug("Put Correct scaler value: 0x202~0x205\n");
			WriteClientI2C_array(client, Reg_RAA278842_720Panel_1080Video);
		}
	}
	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M:
		WriteClientI2C(client, I2C_ID_8842, 0xFF, 0x00);
		WriteClientI2C(client, I2C_ID_8842, 0xE2, 0x01);
		break;
	case AHL_VIDEO_ID_1280X720P60:
	case AHL_VIDEO_ID_1920X1080P30:
	case AHL_VIDEO_ID_1280X720P59_94:
	case AHL_VIDEO_ID_1280X720P30_74M:
		WriteClientI2C(client, I2C_ID_8842, 0xFF, 0x00); 
		WriteClientI2C(client, I2C_ID_8842, 0xE2, 0x00);
		break;
	default:
		break;
	}
}
#endif


/**
 * ==================================================================
 * RAA279974 PLL routine
 * ==================================================================
 */

/*
 * BKFYI. the download table includes the PLL. 
 *        Below is only for debug.
 */
struct RAA279974_PLL {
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

struct RAA279974_PLL raa279974_pll_table[] = {
	/*input  @1/60 lane	 pclk   N M	     VCO    P1Div Pmipi name		 */
	{720,"P", 1,30,4,	 37125, 1,22,  /*594*/   8*2,  1*8, "720P30_37 UYVY 4"},
	{720,"P", 1,30,2,	 37125, 1,44, /*1188*/  16*2,  1*8, "720P30_37 UYVY 2"},
	{720,"P", 1,60,4,	 74250, 1,44, /*1188*/   8*2,  1*8, "720P60 UYVY 4"},
	{1080,"P",1,30,4,	 74250, 1,44, /*1188*/   8*2,  1*8, "1080P30 UYVY 4"},
	{720,"P",100,5994,4, 74176, 1,44, /*1188*/   8*2,  1*8, "720P59.94 UYVY 4"},
	{720,"P", 1,30,4,	 74250, 1,44, /*1188*/   8*2,  1*8, "720P30_74 UYVY 4"},

	{480,"I", 1,60,1,	 13500, 1,16,  /*432*/  16*2,  2*8, "480I UYVY 1"},
	{576,"I", 1,50,1,	 13500, 1,16,  /*432*/  16*2,  2*8, "576I UYVY 1"},

	{720,"P", 1,15,4,	 18562, 1,44,  /*594*/   8*2,  1*8, "720P30_15 UYVY 4"},

	{0}
};

/**
 * calculate PLL
 *
 * it is only for debugging, s_fmt will overwite these values 
 */
STATIC void raa279974_set_mipitx_pll(struct raa279974_state *state)
{
	struct v4l2_mbus_framefmt *p_format;
	char field;
	int n,m;
	int vco=0;
	int p1div,pmipi;
	int pxl, bclk;
	int i;
	u32 numerator, denominator;

	p_format = &state->m_format[RAA279974_PORT_CSI2];

	field = p_format->field == V4L2_FIELD_NONE ? 'P':'I';

	for(i=0; ;i++) {
		if(raa279974_pll_table[i].height==0)
			break;

		if(p_format->height == raa279974_pll_table[i].height
		&& field == raa279974_pll_table[i].field[0]
		&& state->lanes == raa279974_pll_table[i].lane
		) {
			raa279974_convert_interval_100(&state->m_fi[RAA279974_PORT_CSI2],
				&numerator, &denominator);

			if(raa279974_pll_table[i].numerator == 1) {
				if(numerator != (raa279974_pll_table[i].numerator*100)
				|| denominator != (raa279974_pll_table[i].denominator*100))
					continue;
			}
			else {
				if(numerator != (raa279974_pll_table[i].numerator)
				|| denominator != (raa279974_pll_table[i].denominator))
					continue;
			}

			if(p_format->height == 720) {
				pxl = (int)(state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock / 1000);
				if(pxl != raa279974_pll_table[i].pclk)
					continue;
			}

			n = raa279974_pll_table[i].n;
			m = raa279974_pll_table[i].m;
			p1div = raa279974_pll_table[i].p1div;
			pmipi = raa279974_pll_table[i].pmipi;

			vco = 27 * m / n;
			pxl = vco / p1div;
			bclk = vco / pmipi;
			break;
		}
	}
	bk_pr_debugxx("PLL %d%s@%d/%d lane:%d %lldkHz\n",
		p_format->height,
		p_format->field==V4L2_FIELD_NONE ? "P":"I",
		state->m_fi[RAA279974_PORT_CSI2].interval.numerator,
		state->m_fi[RAA279974_PORT_CSI2].interval.denominator,
		state->lanes,
		state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock / 1000);
	if(vco==0) {
		bk_pr_debug("	VCO==0\n");
		return;
	}
	bk_pr_debugxx("	n:%d m:%d vco:%d p1div:%d pxl:%d pmipi:%d bclk:%d\n",
		n,m,vco, p1div/2,pxl, pmipi/8, bclk);

	if(state->is_dummy)
		return;

#if 0
	//test only, 
	raa279974_mipitx_write_pll(state, p1div, n,m, pmipi);
#endif
}


/**
 * ==================================================================
 * Update AHL/CVBS tables
 * ==================================================================
 */

static int raa279974_download_init_tables_2CH_2LANE(struct raa279974_state *state);
static int raa279974_download_init_tables_2CH_4LANE(struct raa279974_state *state);
static int raa279974_download_init_tables_1CH_2LANE(struct raa279974_state *state);
static int raa279974_download_init_tables_1CH_1LANE(struct raa279974_state *state);

/**
 * download init register values
 *
 * @see R0F0 PLL_P3MIPI
 * @see R0F1 PLL_P1
 * @see R0F2 PLL_PRE(N)
 * @see R0F3 PLL_FB(M)
 *
 * @see R120 FRONT_CTRL                                           \n
 *	  [7:6] AHL_CSTM_TYPE                                         \n
 *			  0: AHL standard mode                                \n
 *			  3: Vertical Total Line is defined by AHL_CSTM_LINE  \n
 *				 Horizontal Total Pixel is defined by AHL_MODE    \n
 *	  [3] Max Window                                              \n
 *	  [2:0] AHL_MODE. 1xx:SD, 000:720P30(74.25MHz) 001:720P60 010:1080P30
 * @see R125[7:0] Vertical Total Line Number[7:0]
 * @see R126[1:0] Vertical Total Line Number[9:8]
 * @see R166[7]  FscDTOMode
 * @see R166[6:0]R167[7:0]R168[7:0]R169[7:0]	 FSCDTO_CTL
 * @see R1EA[4:0]R1EB[7:0] Input Cropping total h-active pixel number
 * @see R1EC[4:0]R1ED[7:0] Input Cropping total v-active pixel number
 * @see R1EE[4:0]R1EF[7:0] Input Cropping h-active start position
 * @see R1F0[4:0]R1F1[7:0] Input Cropping v-active start position
 *
 * @code
 *		  FSC R266~R269
 * default  0x2913 0x892E
 * 720P30   0x2909 0x07E4
 * 720P60   0x2913 0x892E
 * 1080P30  0x2913 0x892E
 * 720P59   0xA909 0x07E4
 * @endcode
 */
STATIC int raa279974_download_init_tables(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	int chn;
	int max_chn = get_max_channels(state);
	u8 page;
	int ret;
	
	if(max_chn == 2) { /* 2Channel */
		if(state->lanes == 2)
			ret = raa279974_download_init_tables_2CH_2LANE(state);
		else
			ret = raa279974_download_init_tables_2CH_4LANE(state);

		raa279974_enable_testpattern_for_unused_channel(state);
		return ret;
	}
	if(max_chn == 1) { /* 1Channel */
		/* Why do you want to use raa279974 ? We have raa279972 */
		if(state->lanes == 2)
			ret = raa279974_download_init_tables_1CH_2LANE(state);
		else
			ret = raa279974_download_init_tables_1CH_1LANE(state);

		raa279974_enable_testpattern_for_unused_channel(state);
		return ret;
	}
	
	bk_pr_debug("%s vid_format:%d lane:%d\n", __func__,
		state->vid_format[RAA279974_PORT_CSI2],
		state->lanes);

	if(state->is_dummy)
		return 0;

	WriteI2C_array(state, Reg_RAA279974_Init, 0);

	ReadI2C(client, 0xFF, &page);

	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M:
		WriteI2C_array(state, Reg_RAA279974_720P30_37M_4CH_4LANE, 0);
		/* for AHD Camera. I only have array for 720P30_37M_4CH_4LANE */
		for(chn=0; chn < 4 /* max_chn */; chn++) {
			if(state->vid_source[chn] == 2)
				WriteI2C_array(state, Reg_RAA279974_AHD_720P30_37M_4CH_4LANE, chn+1);
		}
		if(state->lanes == 2) /* Patch for 720P30_37M 4CH 2Lane. */
			WriteI2C_array(state, Reg_RAA279974_720P30_37M_4CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P60:
		WriteI2C_array(state, Reg_RAA279974_720P60_4CH_4LANE, 0);
		break;

	case AHL_VIDEO_ID_1920X1080P30:
		WriteI2C_array(state, Reg_RAA279974_1080P30_4CH_4LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P59_94:
		WriteI2C_array(state, Reg_RAA279974_720P60_4CH_4LANE, 0);
		WriteI2C_array(state, Reg_RAA279974_FscDTO_720p59, 0);
		break; 

	case AHL_VIDEO_ID_1280X720P30_74M:
		WriteI2C_array(state, Reg_RAA279974_720P30_74M_4CH_4LANE, 0);
		break;

	default:
		bk_pr_err("%s Err invalid state->vid_format:%d\n", 
				__func__, state->vid_format[0]); 
		break;
	}

	if(is_multi_format(state)) {
		for(chn=0; chn < 4 /*max_chn*/; chn++)
			update_multi_format_input(state, chn);
	}
	for(chn=0; chn < max_chn; chn++) {
		if(state->vid_media[chn]==2) {
			/* if MIPIRX use Pre-Amp gain x1, depend on the board design. */
			raa279974_ahl_pre_amp_gain(state, chn, 0);
		}
	}
	if(state->vc_swap != 0xE4) /* [7:6]CH3=11b [5:4]CH2=10b [3:2]CH1=01b [1:0]CH0=00b */
		raa279974_mipitx_vc(state, state->vc_swap);

	/* DPHY Reset */
	raa279974_mipitx_dphy_reset(state);
	
	WriteI2C(client, 0xFF, page);

	return 0;
}

/*
 * Download 9974 tables for 2CH 2Lane
 */
STATIC int raa279974_download_init_tables_2CH_2LANE(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	int chn;
	//int max_chn = get_max_channels(state);
	u8 page;

	bk_pr_debug("%s vid_format:%d lane:%d\n", __func__,
		state->vid_format[RAA279974_PORT_CSI2],
		state->lanes);

	if(state->is_dummy)
		return 0;

	WriteI2C_array(state, Reg_RAA279974_Init, 0);

	ReadI2C(client, 0xFF, &page);

	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M:
		WriteI2C_array(state, Reg_RAA279974_720P30_37M_2CH_2LANE, 0);
		/* for AHD Camera. I only have array for 720P30_37M_4CH_4LANE */
		//for(chn=0; chn < max_chn; chn++) {
		//	if(state->vid_source[chn] == 2)
		//		WriteI2C_array(state, Reg_RAA279974_AHD_720P30_37M_4CH_4LANE, chn+1);
		//}
		//if(state->lanes == 2) /* Patch for 720P30_37M 4CH 2Lane. */
		//	WriteI2C_array(state, Reg_RAA279974_720P30_37M_4CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P60:
		WriteI2C_array(state, Reg_RAA279974_720P60_2CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1920X1080P30:
		WriteI2C_array(state, Reg_RAA279974_1080P30_2CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P59_94:
		WriteI2C_array(state, Reg_RAA279974_720P60_2CH_2LANE, 0);
		WriteI2C_array(state, Reg_RAA279974_FscDTO_720p59, 0);
		break; 

	case AHL_VIDEO_ID_1280X720P30_74M:
		WriteI2C_array(state, Reg_RAA279974_720P30_74M_2CH_2LANE, 0);
		break;

	default:
		bk_pr_err("%s Err invalid state->vid_format:%d\n", 
				__func__, state->vid_format[0]); 
		break;
	}

	if(is_multi_format(state)) {
		for(chn=0; chn < 2; chn++)
			update_multi_format_input(state, chn);
	}
	for(chn=0; chn < 2; chn++) {
		if(state->vid_media[chn]==2) {
			/* if MIPIRX use Pre-Amp gain x1, depend on the board design. */
			raa279974_ahl_pre_amp_gain(state, chn, 0);
		}
	}
	if(state->vc_swap != 0xE4) /* [7:6]CH3=11b [5:4]CH2=10b [3:2]CH1=01b [1:0]CH0=00b */
		raa279974_mipitx_vc(state, state->vc_swap);

	/* DPHY Reset */
	raa279974_mipitx_dphy_reset(state);

	WriteI2C(client, 0xFF, page);

	return 0;
}

/*
 * Download 9974 tables for 2CH 4Lane
 */
STATIC int raa279974_download_init_tables_2CH_4LANE(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	int chn;
	//int max_chn = get_max_channels(state);
	u8 page;

	bk_pr_debug("%s vid_format:%d lane:%d\n", __func__,
		state->vid_format[RAA279974_PORT_CSI2],
		state->lanes);

	if(state->is_dummy)
		return 0;

	WriteI2C_array(state, Reg_RAA279974_Init, 0);

	ReadI2C(client, 0xFF, &page);

	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M:
		WriteI2C_array(state, Reg_RAA279974_720P30_37M_2CH_4LANE, 0);
		/* for AHD Camera. I only have array for 720P30_37M_4CH_4LANE */
		//for(chn=0; chn < max_chn; chn++) {
		//	if(state->vid_source[chn] == 2)
		//		WriteI2C_array(state, Reg_RAA279974_AHD_720P30_37M_4CH_4LANE, chn+1);
		//}
		//if(state->lanes == 2) /* Patch for 720P30_37M 4CH 2Lane. */
		//	WriteI2C_array(state, Reg_RAA279974_720P30_37M_4CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P60:
		WriteI2C_array(state, Reg_RAA279974_720P60_2CH_4LANE, 0);
		break;

	case AHL_VIDEO_ID_1920X1080P30:
		WriteI2C_array(state, Reg_RAA279974_1080P30_2CH_4LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P59_94:
		WriteI2C_array(state, Reg_RAA279974_720P60_2CH_4LANE, 0);
		WriteI2C_array(state, Reg_RAA279974_FscDTO_720p59, 0);
		break; 

	case AHL_VIDEO_ID_1280X720P30_74M:
		WriteI2C_array(state, Reg_RAA279974_720P30_74M_2CH_4LANE, 0);
		break;

	default:
		bk_pr_err("%s Err invalid state->vid_format:%d\n", 
				__func__, state->vid_format[0]); 
		break;
	}

	if(is_multi_format(state)) {
		for(chn=0; chn < 2; chn++)
			update_multi_format_input(state, chn);
	}
	for(chn=0; chn < 2; chn++) {
		if(state->vid_media[chn]==2) {
			/* if MIPIRX use Pre-Amp gain x1, depend on the board design. */
			raa279974_ahl_pre_amp_gain(state, chn, 0);
		}
	}
	if(state->vc_swap != 0xE4) /* [7:6]CH3=11b [5:4]CH2=10b [3:2]CH1=01b [1:0]CH0=00b */
		raa279974_mipitx_vc(state, state->vc_swap);

	/* DPHY Reset */
	raa279974_mipitx_dphy_reset(state);
	
	WriteI2C(client, 0xFF, page);

	return 0;
}

/*
 * Download 9974 tables for 1CH 2Lane
 */
STATIC int raa279974_download_init_tables_1CH_2LANE(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	int chn;
	//int max_chn = get_max_channels(state);
	u8 page;

	bk_pr_debug("%s vid_format:%d lane:%d\n", __func__,
		state->vid_format[RAA279974_PORT_CSI2],
		state->lanes);

	if(state->is_dummy)
		return 0;

	WriteI2C_array(state, Reg_RAA279974_Init, 0);

	ReadI2C(client, 0xFF, &page);

	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M:
		WriteI2C_array(state, Reg_RAA279974_720P30_37M_1CH_2LANE, 0);
		/* for AHD Camera. I only have array for 720P30_37M_4CH_4LANE */
		//for(chn=0; chn < max_chn; chn++) {
		//	if(state->vid_source[chn] == 2)
		//		WriteI2C_array(state, Reg_RAA279974_AHD_720P30_37M_4CH_4LANE, chn+1);
		//}
		//if(state->lanes == 2) /* Patch for 720P30_37M 4CH 2Lane. */
		//	WriteI2C_array(state, Reg_RAA279974_720P30_37M_4CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P60:
		WriteI2C_array(state, Reg_RAA279974_720P60_1CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1920X1080P30:
		WriteI2C_array(state, Reg_RAA279974_1080P30_1CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P59_94:
		WriteI2C_array(state, Reg_RAA279974_720P60_1CH_2LANE, 0);
		WriteI2C_array(state, Reg_RAA279974_FscDTO_720p59, 0);
		break; 

	case AHL_VIDEO_ID_1280X720P30_74M:
		WriteI2C_array(state, Reg_RAA279974_720P30_74M_1CH_2LANE, 0);
		break;

	default:
		bk_pr_err("%s Err invalid state->vid_format:%d\n", 
				__func__, state->vid_format[0]); 
		break;
	}

	if(is_multi_format(state)) {
		for(chn=0; chn < 1; chn++)
			update_multi_format_input(state, chn);
	}
	for(chn=0; chn < 1; chn++) {
		if(state->vid_media[chn]==2) {
			/* if MIPIRX use Pre-Amp gain x1, depend on the board design. */
			raa279974_ahl_pre_amp_gain(state, chn, 0);
		}
	}
	if(state->vc_swap != 0xE4) /* [7:6]CH3=11b [5:4]CH2=10b [3:2]CH1=01b [1:0]CH0=00b */
		raa279974_mipitx_vc(state, state->vc_swap);

	/* DPHY Reset */
	raa279974_mipitx_dphy_reset(state);
	
	WriteI2C(client, 0xFF, page);

	return 0;
}

/*
 * Download 9974 tables for 1CH 1Lane
 */
STATIC int raa279974_download_init_tables_1CH_1LANE(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	int chn;
	//int max_chn = get_max_channels(state);
	u8 page;

	bk_pr_debug("%s vid_format:%d lane:%d\n", __func__,
		state->vid_format[RAA279974_PORT_CSI2],
		state->lanes);

	if(state->is_dummy)
		return 0;

	WriteI2C_array(state, Reg_RAA279974_Init, 0);

	ReadI2C(client, 0xFF, &page);

	switch(state->vid_format[RAA279974_PORT_CSI2]) {
	case AHL_VIDEO_ID_1280X720P30_37M:
		WriteI2C_array(state, Reg_RAA279974_720P30_37M_1CH_1LANE, 0);
		/* for AHD Camera. I only have array for 720P30_37M_4CH_4LANE */
		//for(chn=0; chn < max_chn; chn++) {
		//	if(state->vid_source[chn] == 2)
		//		WriteI2C_array(state, Reg_RAA279974_AHD_720P30_37M_4CH_4LANE, chn+1);
		//}
		//if(state->lanes == 2) /* Patch for 720P30_37M 4CH 2Lane. */
		//	WriteI2C_array(state, Reg_RAA279974_720P30_37M_4CH_2LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P60:
		WriteI2C_array(state, Reg_RAA279974_720P60_1CH_1LANE, 0);
		break;

	case AHL_VIDEO_ID_1920X1080P30:
		WriteI2C_array(state, Reg_RAA279974_1080P30_1CH_1LANE, 0);
		break;

	case AHL_VIDEO_ID_1280X720P59_94:
		WriteI2C_array(state, Reg_RAA279974_720P60_1CH_1LANE, 0);
		WriteI2C_array(state, Reg_RAA279974_FscDTO_720p59, 0);
		break; 

	case AHL_VIDEO_ID_1280X720P30_74M:
		WriteI2C_array(state, Reg_RAA279974_720P30_74M_1CH_1LANE, 0);
		break;

	default:
		bk_pr_err("%s Err invalid state->vid_format:%d\n", 
				__func__, state->vid_format[0]); 
		break;
	}

	if(is_multi_format(state)) {
		for(chn=0; chn < 1; chn++)
			update_multi_format_input(state, chn);
	}
	for(chn=0; chn < 1; chn++) {
		if(state->vid_media[chn]==2) {
			/* if MIPIRX use Pre-Amp gain x1, depend on the board design. */
			raa279974_ahl_pre_amp_gain(state, chn, 0);
		}
	}
	if(state->vc_swap != 0xE4) /* [7:6]CH3=11b [5:4]CH2=10b [3:2]CH1=01b [1:0]CH0=00b */
		raa279974_mipitx_vc(state, state->vc_swap);

	/* DPHY Reset */
	raa279974_mipitx_dphy_reset(state);
	
	WriteI2C(client, 0xFF, page);

	return 0;
}

/*
 * ==================================================================
 * 9974+CCH
 * ==================================================================
 */


/**
 * download CCH table
 */
STATIC int raa279974_cch_download_tables(struct raa279974_state *state, int chn, int info_msg)
{
	int ret;

	if(state->cch[chn] != CCH_ENABLED)
		return 0;
	/* AHD does not support CCH */
	if(state->vid_source[chn] == 2) 
		return 0;

	WriteCC_array(state, chn, Reg_RAA279971_Init);

	if(state->vid_source[chn]==0) {
		/* ISP input */

		if(state->vid_format[chn] != 0) {
			bk_pr_err("%s ch%d Err ISP support only 720P30\n", __func__, chn);
			return -1;
		}

		switch(state->vid_media[chn]) {
		case 0: /* DVP */
			WriteCC_array(state, chn, Reg_RAA279971_ISP_DVP);
			break;
		case 1: /* BT656 */
			raa279974_OX01F_read_id(state, chn, info_msg);
			WriteCC_array(state, chn, Reg_RAA279971_ISP_BT656);
			/* RAE10[6] CCIR656 Crop Enable */
			WriteCC_21LE(state, chn, ALIAS_ID_OX01F, 0xAE10, 0x40);
			break;
		case 2: /* MIPIRX */
			WriteCC_array(state, chn, Reg_RAA279971_ISP_MIPI);
			raa279971_reset_mipirx(state, chn);
			break;
		default:
			bk_pr_err("%s ch%d Err ISP Invalid media:%d\n", __func__,
				chn, state->vid_media[chn]);
			return -3;
		} 
	}
	else {
		/* HDMI input */

		switch(state->vid_media[chn]) {
		case 0: /* DVP */
			bk_pr_err("%s ch%d Err HDMI+DVP\n", __func__, chn);
			return -4;

		case 1: /*  SiI9135 (8bit) =>  BT656 */
			ret = raa279974_SIL9135_read_id(state, chn, info_msg);
			if(ret) {
				bk_pr_debug("%s ch%d Err SIL9135_read_id\n",__func__, chn);
				return ret;
			}
			WriteCC_array(state, chn, Reg_SIL9135_8bitInit);
				
			switch(state->vid_format[chn]) {
			case AHL_VIDEO_ID_1280X720P30_37M:
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_BT656_720P30_37M);
				break;
			case AHL_VIDEO_ID_1280X720P60:
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_BT656_720P60);
				break;
			case AHL_VIDEO_ID_1920X1080P30:
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_BT656_1080P30);
				break;
			case AHL_VIDEO_ID_1280X720P30_74M:
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_BT656_720P30_74M);
				break;
			case AHL_VIDEO_ID_1280X720P59_94:
			default:
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_BT656_720P60);
				break;
			}
			break;

		case 2: /* SiI9135 (16bit) => TC358748 => MIPIRX */
			ret = raa279974_SIL9135_read_id(state, chn, info_msg);
			if(ret) {
				bk_pr_debug("%s ch%d Err SIL9135_read_id\n",__func__, chn);
				return ret;
			}
			WriteCC_array(state, chn, Reg_SIL9135_16bitInit);
			ret = raa279974_TC358748_read_id(state, chn, info_msg);
			if(ret) {
				bk_pr_debug("%s ch%d Err TC358748_read_id\n",__func__, chn);
				return ret;
			}
			switch(state->vid_format[chn]) {
			case AHL_VIDEO_ID_1280X720P30_37M:
				WriteCC_multi_array(state, chn, TC358748_720p30_37M);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_37M);
				break;
			case AHL_VIDEO_ID_1280X720P60:
				WriteCC_multi_array(state, chn, TC358748_720p60);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			case AHL_VIDEO_ID_1920X1080P30:
				WriteCC_multi_array(state, chn, TC358748_1080p30);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_1080P30);
				break;
			case AHL_VIDEO_ID_1280X720P30_74M: 
				WriteCC_multi_array(state, chn, TC358748_720p30_74M);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_74M);
				break;
			case AHL_VIDEO_ID_1280X720P59_94:
			default:
				WriteCC_multi_array(state, chn, TC358748_720p60);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			}
			raa279971_reset_mipirx(state, chn);
			break;

		default:
			bk_pr_err("%s ch%d Err HDMI+media:%d\n", __func__, chn, state->vid_media[chn]);
			return -5;
		}
	}
	return 0;
}

/**
 * wait CCH client signals
 *
 * 	wait SIL9135 if used
 * 	wait 9971 mipi rx if used
 * 	wait 9971 signal
 * if failed, enable 9971_testpattern.
 */
STATIC int raa279974_cch_wait_client_signal(struct raa279974_state *state, int chn)
{
	int ret;

	if(state->cch[chn] != CCH_ENABLED)
		return 0;

	if(state->vid_source[chn] == 1) {
		ret = raa279974_SIL9135_wait(state, 200, chn);
		if(ret) {
			bk_pr_debug("%s ch%d Err SIL9135_wait\n", __func__, chn);
			raa279971_set_testpattern(state, chn, 1);
			return ret;
		}
		if(state->vid_media[chn] == 2) {
			ret = raa279971_mipirx_wait(state, 200, chn);
			if(ret) {
				bk_pr_debug("%s ch%d Err 9971_mipirx_wait\n", __func__, chn);
				raa279971_set_testpattern(state, chn, 1);
				return ret;
			}
		}
	}
	
	ret = raa279971_wait_signal(state, 100, chn);
	if(ret) {
		if(state->debug == 0)
			return ret;

		if(state->vid_source[chn]==0) {
			/* I can not control OX01F on ISP. Do not enable 9971 testpattern */
			DumpRegisters(state, chn);
			return ret; /* to enable 9974_testpattern */
		}

		/* en 9971 testpattern */
		raa279971_set_testpattern(state, chn, 1);
		return ret;
	}
	return 0;
}



/**
 * update Remote ALH TX
 *
 * TC358748 need the SIL9135 clock on RAA279971_AHL_R12.
 * Download SIL9135 table and then check TC358748 ID.
 *
 * @code
 *  vid_source  vid_media      vid_format
 *  ----        ----           ----
 *  ISP         DVP            720p30
 *              BT656          720P30
 *              MIPIRX         720P30 (TBD)   
 *  
 *  HDMI        DVP            X
 *              BT656(8bit)    720p30, 720p60, 1080p30
 *              MIPIRX(16bit)  720p30, 720p60, 1080p30
 *              Note: TC358748 need to initialize SIL9135 first to get Clock.
 *
 *  AHD         Do not care.   720P30 only
 * @endcode
 */
STATIC int raa279974_cch_update_remote(struct raa279974_state *state, int info_msg)
{
	int chn;
	int max_chn = 4; /* if you want to skip the unused channel, use get_max_channels(state); */
	int ret;

	if(state->is_dummy)
		return 0;

	//if(state->cch[0] == CCH_DISABLED
	//&& state->cch[1] == CCH_DISABLED
	//&& state->cch[2] == CCH_DISABLED
	//&& state->cch[3] == CCH_DISABLED)
	//	return 0;
		
	bk_pr_debug("cch_update_remote\n");

		
	/* BKFYI: It will take care AHD Camera option */
	ret = raa279974_cch_init(state);
	if(ret) {
		bk_pr_err("%s Err cch_init()!!! Stop here !!!\n",__func__);
		return -1;
	}

	/* print cch source media format value */
	for(chn=0; chn < max_chn; chn++) {
		if(state->cch[chn] == CCH_DISABLED)
			continue;
		bk_pr_debug("%s ch%d source:%d media:%d format:%d \n",  __func__,chn,
			state->vid_source[chn], state->vid_media[chn], state->vid_format[chn]);
	}
	ret = raa289974_check_vid_combination(state);
	if(ret) 
		return ret;

	raa279971_read_id_all(state, info_msg);

	for(chn=0; chn < max_chn; chn++) {
		ret = raa279974_cch_download_tables(state, chn, info_msg);
		if(ret) {
			/* You have a wrong configuration. I will stop here */
			bk_pr_debug("%s:%d Err ch%d\n", __func__, __LINE__, chn);
			return ret;
		}
	}

	ret = 0;
	for(chn=0; chn < max_chn; chn++) {
		ret |= raa279974_cch_wait_client_signal(state, chn);
		if(ret)
			bk_pr_debug("%s:%d Err on ch%d\n", __func__, __LINE__, chn);
	}

	return ret;
}

/**
 * reinit cch
 *
 *
 * if success, need to execute raa279974_ahl_ch_calib().                   \n
 * After this func, execute check_and_set testpattern after this function.
 */
STATIC int raa279974_cch_reinit(struct raa279974_state *state, int chn)
{
	int ret;
	
	if(state->cch[chn] == CCH_DISABLED)
		return 0;

	/* raa279974_cch_init() or */
	state->cch[chn] = CCH_ENABLED; /* Enable first */
	ret = raa279974_cch_start(state, chn);
	if (ret) {
		bk_pr_err("%s cch_start Failed on ch%d\n", __func__,chn);
		state->cch[chn] = CCH_UNKNOWN; /* Failed. If you want, enable 9971 TestPattern */
		return 1;
	}
	bk_pr_debug("%s cch_start OK on ch%d\n", __func__,chn);

	
	/* read 9971 ID to confirm CCH connection */
	ret = raa279971_read_id(state, 0, chn);
	if(ret) {
		/* BKFYI: state->cch[chn] will be CCH_UNKNOWN */
		return 2;
	}

	/* download 9971 tables */
	ret = raa279974_cch_download_tables(state, chn, 0 /*info_msg*/);
	if(ret) {
		/* please execute check_and_set_testpattern(). */
		return ret;
	}
	
	/* check client signal. If failed turn on 9971_testpattern */
	ret = raa279974_cch_wait_client_signal(state, chn);
	if(ret) {
		/* please execute check_and_set_testpattern(). */
		return ret;
	}
	
	bk_pr_debug("%s ch%d successed\n", __func__,chn);
	return 0;
}


/**
 * ==================================================================
 * 9974_mipi
 * ==================================================================
 */

/**
 * read video info. on the current mode 
 *
 * @code
 * for each channel
 *   print SIL9135 if used
 *   printf 9971_mipirx if used
 *   print 9971_video_size if used
 *   print ahl video size
 * print current PLL
 * print MIPITX height is removed to reduce boot-up time.
 * @endcode
 */
STATIC void raa279974_print_all_current_video_size(struct raa279974_state *state)
{
	int max_chn = 4; /* if you want to skip the unused channel, use get_max_channels(state); */
	int chn;
	int ret;

	if(state->is_dummy || state->debug == 0)
		return;

	for(chn=0; chn < max_chn; chn++) {
		/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
		if(state->cch[chn] == CCH_ENABLED) {
			if(state->vid_source[chn]==1) {
				/* On HDMI mode. Read SIL9135. If MIPIRX, read TC358748 */
				raa279974_SIL9135_read_video_size(state, chn);
				if(state->vid_media[chn] == 2)
					raa279971_mipirx_read_video_size(state, chn);
			}
			raa279971_read_video_size(state, chn);
		}
		ret = raa279974_ahl_has_signal(state, chn);
		if(ret==0)
			raa279974_ahl_print_video_size(state, chn);
	}

	raa279974_mipitx_read_pll(state);
	/* below use wait. To reduce boot-up time, removed */
	//--- raa279974_mipitx_wait_signal_print_video_size(state);

	return;
}


/**
 * download chip registers for AHL(AHL)
 *
 * @code
 * caller
 *  probe
 *  raa279974_ops_s_frame_interval
 *  raa279974_ops_s_dv_timings
 *  raa279974_ops_set_format
 * @endcode
 */
STATIC int raa279974_mipi_update_ahl(struct raa279974_state *state, int chn, const char *func)
{
	int ret;
	int chn_index;
	__u64	pixelclock;

	if(state->is_dummy) {
		pixelclock = state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock;
		/* if PseudoFrame, adjust pixelclock, because it will use 1CH only */
		if(state->PseudoFrame)
			pixelclock *= state->PseudoFrame;
		raa279974_set_pixelrate(&state->sd, pixelclock);
		return 0;
	}

	ret = raa279974_download_init_tables(state);
	if (ret) {
		bk_pr_err("%s Fail raa279974_download_init_tables()\n",func);
		return -EINVAL;
	}
	ret = raa279974_cch_update_remote(state, 0);
	//BKFYI: Ignore ret for testpattern

	if(chn == RAA279974_PORT_CSI2) {
		for(chn_index=0; chn_index < 4; chn_index++)
			raa279974_ahl_ch_calib(state, chn_index);

		pixelclock = state->m_timings[chn].bt.pixelclock;
		if(state->PseudoFrame) {
			raa279974_set_pseudoframe(state, state->m_timings[chn].bt.height);
			pixelclock *= state->PseudoFrame;
		}
		raa279974_set_pixelrate(&state->sd, pixelclock);

		raa279974_set_mipitx_pll(state);
	}
	else {
		raa279974_ahl_ch_calib(state, chn);
	}

	raa279974_mipitx_csi_reset(state,0);
	raa279974_mipitx_csi_reset(state,1);
	raa279974_print_all_current_video_size(state);
	raa279974_check_and_set_testpattern(state);

	return 0;
}

/**
 * download chip registers for AFE(CVBS)
 */
STATIC int raa279974_mipi_update_afe(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy) {
		raa279974_set_pixelrate(&state->sd, 13500000);
		return 0;
	}

	raa279974_mipitx_csi_reset(state, 0);
	if(state->curr_norm & V4L2_STD_525_60) {
		bk_pr_debug("%s NTSC %dlane\n",__func__, state->lanes);
		switch(state->lanes) {
		case 4:
			WriteI2CS(client, raa279974_regs_mipi_ntsc_4lane, ARRAY_SIZE(raa279974_regs_mipi_ntsc_4lane));
			break;
		case 2:
			WriteI2CS(client, raa279974_regs_mipi_ntsc_2lane, ARRAY_SIZE(raa279974_regs_mipi_ntsc_2lane));
			break;
		default:
			WriteI2CS(client, raa279974_regs_mipi_ntsc_1lane, ARRAY_SIZE(raa279974_regs_mipi_ntsc_1lane));
			break;
		}
	}
	else {
		bk_pr_debug("%s PAL\n",__func__);
		WriteI2CS(client, raa279974_regs_mipi_pal, ARRAY_SIZE(raa279974_regs_mipi_pal));
	}
	//if(state->vc != 0x01)
	//	raa279974_set_vc(state);
	raa279974_mipitx_csi_reset(state, 1);

	raa279974_afe_wait_stable_std(state);
	raa279974_afe_wait_signal(state);

	raa279974_set_pixelrate(&state->sd, 13500000);
	raa279974_set_mipitx_pll(state);

	return 0;
}



/*
 * ==================================================================
 * 
 * ==================================================================
 */

/**
 * Check & Init Default
 */
STATIC int raa279974_init_chip_registers(struct raa279974_state *state)
{
	int max_chn = 4; /* if you want to skip the unused channel, use get_max_channels(state); */
	int chn;

	print_video_format(state, RAA279974_PORT_CSI2, __func__);
	
	if(is_multi_format(state)) {
		for(chn=0; chn < max_chn; chn++) 
			print_video_format(state, chn, __func__);
	}

	if(state->is_dummy)
		return 0;

	raa279974_download_init_tables(state);

	return 0;
}

/**
 *
 * we using the slave mode, with CCH.
 * We do not need "state->i2c_clients[i] =
 *	i2c_new_dummy(client->adapter, 7bit_client_i2c_address);"
 *
 * execute raa279974_cch_update_remote()
 */
STATIC int raa279974_init_clients(struct raa279974_state *state)
{
	int ret;

	ret = raa279974_cch_update_remote(state, 1);
	if(ret)
		return ret;
	
	bk_pr_debug("%s panel:%d \n", __func__, state->panel);
#ifdef SUPPORT_8842
	/* BKFYI: If it failed, it will has "state->panel=0" */
	tw8842_read_id(state, info_msg);
	tw8842_init(state);
#else
	/* disable TW8842 Panel */
	state->panel = 0;
#endif

	return 0;
}

/**
 * we using the slave mode, 
 * we do not need "i2c_unregister_device(state->i2c_clients[i]);"
 */
STATIC void raa279974_unregister_clients(struct raa279974_state *state)
{
	/* nothing to do */
}



/*
 * ==================================================================
 * V4L2 Interface
 * ==================================================================
 */

/*
 * ------------------------------------------------------------------
 * V4L2 Interface helper
 * ------------------------------------------------------------------
 */
 
/**
 * find video index
 *
 * @param state
 * @param chn
 * @param pixelclock. if 0, skip.
 * @return
 *	0:success other:failed
 *
 * @code
 * input
 *  state->m_format[].width, state->m_format[].height, state->m_format[].field
 *  state->m_format[].code, state->lanes
 *  state->fi
 * and pixelclock
 *
 * output
 *  table index. (start from 0; for 720P30_37MHz)
 *  for state->vid_format 
 *	  struct raa279974_video_standards *p;
 *	  index = raa279974_find_video_index_by_items(state, (pad4 or chn) , (0 or pixelclock));
 *	  p = (struct raa279974_video_standards *)&raa279974_prim_mode_cea[index];
 *	  state->vid_format = p->vid_format;
 *  if failed, 
 *	  return -1.
 * @endcode
 */
STATIC int raa279974_find_video_index_by_items(struct raa279974_state *state, int chn, u64 pixelclock)
{
	struct raa279974_video_standards *p;
	int index;
	int found;
	int max;
	u32 numerator, denominator;
	
	u32 width  = state->m_format[chn].width;
	u32 height = state->m_format[chn].height; 
	u32 interlaced = (state->m_format[chn].field == V4L2_FIELD_NONE ? 0:1);
	u32 pixelformat = code2pixelformat(state->m_format[chn].code);
	u32 lanes = state->lanes;

	if(chn > RAA279974_PORT_CSI2)
		return -1;

	bk_pr_debug("%s search %dx%d%s %d/%dfps %lldHz format:%c%c%c%c lane:%d\n",
		__func__,
		width,height,interlaced ? "I":"P",
		state->m_fi[chn].interval.numerator, state->m_fi[chn].interval.denominator,
		pixelclock,
		__v4l2_fmt(pixelformat),lanes);

	raa279974_convert_interval_100(&state->m_fi[chn],
			&numerator, &denominator);

	max = ARRAY_SIZE(raa279974_prim_mode_cea);
	max -=1;
	for(index=0; index < max; index++) {
		p = (struct raa279974_video_standards *)&raa279974_prim_mode_cea[index];
		found=0;

		if(width == p->timings.bt.width
		&& height == p->timings.bt.height
		&& interlaced == p->timings.bt.interlaced)
			found=1;

		if(found) {
			if(pixelformat && (pixelformat != p->pixelformat))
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

	max = ARRAY_SIZE(raa279974_prim_mode_cea);
	max -=1;
	for(index=0; index < max; index++) {
		p = (struct raa279974_video_standards *)&raa279974_prim_mode_cea[index];
		found=0;
		if(width == p->timings.bt.width
		&& height == p->timings.bt.height
		&& interlaced == p->timings.bt.interlaced)
			found=1;

		if(found) {
			if(pixelformat && (pixelformat != p->pixelformat))
					found=0;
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
 *
 * it will be called if user did not use '--set-dv-bt-timings'
 */
STATIC int raa279974_fill_dv_timings_wo_pixelclock(struct v4l2_subdev *sd,
	int chn,
	struct v4l2_dv_timings *timings)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	struct raa279974_video_standards *pVideoTable;
	int index;

	if (!timings) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	//bk_pr_debug("%s @%d/%d %lldHz\n",__func__,
	//	state->fi.interval.numerator,state->fi.interval.denominator,
	//	state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock);

	/* Note: do not use pixelclock */
	index = raa279974_find_video_index_by_items(state, chn, 0); 
	if(index == -1) {
		bk_pr_err("%s ch%d, can not findout. %dx%d%s %d/%d %s %dLane\n",
			__func__, chn,
			state->m_format[chn].width, state->m_format[chn].height, 
			state->m_format[chn].field == V4L2_FIELD_NONE ? "P":"I",
			state->m_fi[chn].interval.numerator, state->m_fi[chn].interval.denominator,
			state->m_format[chn].code == MEDIA_BUS_FMT_RGB888_1X24 ? "BGR24":"UYVY",
			state->lanes);
		return -EINVAL; 
	}

	pVideoTable = (struct raa279974_video_standards *)&raa279974_prim_mode_cea[index];
	*timings = pVideoTable->timings;

	bk_pr_debug("%s ch%d found index:%d [%s] timings %dx%d %lldHz\n",
		__func__, chn, index, pVideoTable->desc,
		timings->bt.width, timings->bt.height, timings->bt.pixelclock);

	return 0;
}



/**
 * ------------------------------------------------------------------
 * v4l2_subdev_internal_ops
 * ------------------------------------------------------------------
 */

/**
 * raa279974_ops_csi2_registered
 *
 * @see registered 
 */
STATIC int raa279974_ops_csi2_registered(struct v4l2_subdev *sd)
{
	bk_pr_debug("%s Registered %s (%s)", __func__, "AHL", sd->name);
	return 0;
}

static const struct v4l2_subdev_internal_ops raa279974_csi2_internal_ops = {
	.registered = raa279974_ops_csi2_registered,

//---unused-----------------------------------------
/* void (* unregistered) (struct v4l2_subdev *sd); */
/* int (* open) (struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh); */
/* int (* close) (struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh); */
};

/**
 * ------------------------------------------------------
 * Subdev module and controls
 * ------------------------------------------------------
 */

/**
 * set pixelrate for RCAR_CSI2
 */
STATIC int raa279974_set_pixelrate(struct v4l2_subdev *sd, s64 rate)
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
	"Disable",	"0001 CH4",	"0010 CH3",	"0011",
	"0100 CH2",	"0101",	"0110",	"0111",
	"1000 CH1",	"1001",	"1010",	"1011",
	"1100",	"1101",	"1110",	"1111 CH1~CH4"
};

/**
 * vid menu = state->vid_source*3+state->vid_media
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
 * @code
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev1 -l
 *	v4l2-ctl -d /dev/v4l-subdev1 -L
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=15
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=1
 * @endcode
 */
STATIC int raa279974_ops_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct raa279974_state *state = raa279974_ctrl_to_state(ctrl);
	int ret;
	int chn;

	if(ctrl->id == V4L2_CID_PIXEL_RATE)
		/* ReadOnly, To update, use raa279974_set_pixelrate() */
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_BRIGHTNESS:
		raa279974_ie_write_BRIGHTNESS(state, (u8)ctrl->val);
		break;
	case V4L2_CID_CONTRAST:
		raa279974_ie_write_CONTRAST(state, (u8)ctrl->val);
		break;
	case V4L2_CID_SATURATION:
		raa279974_ie_write_SATURATION(state, (u8)ctrl->val);
		break;
	case V4L2_CID_HUE:
		raa279974_ie_write_HUE(state, (u8)ctrl->val);
		break;
	case V4L2_CID_SHARPNESS:
		raa279974_ie_write_SHARPNESS(state, (u8)ctrl->val);
		break;

	case V4L2_CID_TEST_PATTERN:
		raa279974_mipitx_write_TEST_PATTERN(state, (u8)ctrl->val);
		raa279974_mipitx_csi_reset(state,0);
		raa279974_mipitx_csi_reset(state,1);
		break;

	/* update on includes/uapi/linux/v4l2-controls.h */
	case V4L2_CID_9971_CFG: 
		if(state->input == RAA279974_PORT_AFE) {
			bk_pr_err("%s Invalid state->input=%d\n", __func__, state->input);
			return -EINVAL;
		}
		if(state->input == RAA279974_PORT_CSI2) {
			/*
			* BKFYI. 
			* To see the current state->vid_source[], state->vid_media[]
			*   v4l2-ctl -d /dev/v4l-subdev1 --s-routing '4 -> 4[1]'
			* and type
			*   v4l2-ctl -d /dev/v4l-subdev1 --get-ctrl 9971_cfg
			* and assign the other value on the 9971_cfg
			* for example
			*   v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=1
			*   dmesg -c
			* if you can not see the debug message, it means, 
			* you assigned the same 9971_cfg that '--get-ctrl 9971_cfg" has.
			* use other 9971_cfg value between 0~5.
			*/
			bk_pr_debug("%s skip val:%d on state->input=RAA279974_PORT_CSI2\n", 
				__func__, ctrl->val);
			bk_pr_debug("  current ch0:%d:%d:%d ch1:%d:%d:%d ch2:%d:%d:%d ch3:%d:%d:%d\n",
				state->vid_source[0], state->vid_media[0], state->vid_format[0],
				state->vid_source[1], state->vid_media[1], state->vid_format[1],
				state->vid_source[2], state->vid_media[2], state->vid_format[2],
				state->vid_source[3], state->vid_media[3], state->vid_format[3]);
			break;
		}

		ret = raa289974_check_vid_combination(state);
		if(ret)
			return -EINVAL;
			
		/*
		* if state->input was [0..3], 
		* you can change state->vid_source[],state->vid_media[] 
		*/
		chn = state->input;
		if(ctrl->val != (state->vid_source[chn]*3+state->vid_media[chn]) ) {
			if(ctrl->val)
				state->vid_source[chn] = ctrl->val / 3;
			else
				state->vid_source[chn] = 0;
			state->vid_media[chn] = ctrl->val % 3;

			bk_pr_debug("%s Update ch%d source:%s media:%s\n", __func__, 
				state->input,
				state->vid_source[chn] ? "HDMI":"ISP",
				state->vid_media[chn]==0 ? "DVP": \
				state->vid_media[chn]==1 ? "BT656":"MIPIRX");
			
			ret = raa279974_cch_update_remote(state, 0); 
			if(ret) {
				bk_pr_err("%s Err ch%d %s %s\n", __func__, state->input,
					state->vid_source[chn] ? "HDMI":"ISP",
					state->vid_media[chn]==0 ? "DVP": \
					state->vid_media[chn]==1 ? "BT656":"MIPIRX");

				raa279974_check_and_set_testpattern(state);
				return -EINVAL;
			}
			raa279974_ahl_ch_calib(state, chn);

			raa279974_mipitx_csi_reset(state,0);
			raa279974_mipitx_csi_reset(state,1);
			raa279974_print_all_current_video_size(state);
			raa279974_check_and_set_testpattern(state);
		}
		break;

	default:
		return -EINVAL;
	}
	return 0;
}

static const struct v4l2_ctrl_ops raa279974_ctrl_ops = {
	.s_ctrl = raa279974_ops_s_ctrl,
};

/**
 * init user controls
 *
 */
STATIC int raa279974_init_controls(struct raa279974_state *state)
{
	v4l2_ctrl_handler_init(&state->ctrl_hdl, 8);
	
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_PIXEL_RATE, 1, INT_MAX, 1, 1 );

	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_BRIGHTNESS, 0,255, 1, 128);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_CONTRAST, 0,255, 1, 128);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_SATURATION, 0,255, 1, 128);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_HUE, 0,63, 1, 32);

	v4l2_ctrl_new_std(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_SHARPNESS, 0,15, 1, 0);

	v4l2_ctrl_new_std_menu_items(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_TEST_PATTERN, ARRAY_SIZE(ctrl_test_pattern_menu)-1,
		0, 0, ctrl_test_pattern_menu);

	v4l2_ctrl_new_std_menu_items(&state->ctrl_hdl, &raa279974_ctrl_ops,
		V4L2_CID_9971_CFG, ARRAY_SIZE(ctrl_9971_menu)-1,
		0, (state->vid_source[0]*3) + state->vid_media[0], 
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
 * raa279974_ops_core_reset
 *
 * @param sd
 * @param value
 * @see .reset
 */
STATIC int raa279974_ops_core_reset(struct v4l2_subdev *sd, u32 val)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);

	bk_pr_debug("%s sd name[%s] grp_id:0x%x val:%d\n",
		__func__, sd->name, sd->grp_id, val);

	raa279974_mipitx_csi_reset(state, val);
	
	return 0;
}


#if defined(CONFIG_VIDEO_ADV_DEBUG)
/**
 * get register value
 *
 * @see .g_register 
 */
STATIC int raa279974_ops_core_g_register(struct v4l2_subdev *sd, struct v4l2_dbg_register *reg)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(state->is_dummy) {
		reg->val =0xBF;
		return 0;
	}

	if(reg->match.addr != I2C_ID_9974) {
		bk_pr_debug("%s addr:0x%x name:%s\n",__func__,reg->match.addr,reg->match.name); 
		return -EINVAL;
	}
	if(reg->size != 1) {
		bk_pr_debug("%s size %d\n",__func__, reg->size);
		return -EINVAL;
	}

	ReadI2C(client, (u8)reg->reg, (u8 *)&reg->val);
	reg->val &= 0x00FF;
	return 0;
}

/**
 * set register value
 *
 * @see .s_register 
 */
STATIC int raa279974_ops_core_s_register(struct v4l2_subdev *sd, const struct v4l2_dbg_register *reg)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	if(reg->match.addr != I2C_ID_9974) {
		bk_pr_debug("%s addr:0x%x name:%s\n",__func__,reg->match.addr,reg->match.name); 
		return -EINVAL;
	}
	if(reg->size != 1) {
		bk_pr_debug("%s size %d\n",__func__, reg->size);
		return -EINVAL;
	}

	WriteI2C(client, (u8)reg->reg, (u8)reg->val);
	return 0;
}
#endif

/**
 * raa279974_ops_core_s_power
 *
 * @see .s_power
 * 
 * @code
 * on RAA279974_PORT_AFE,
 *  need R675[7]=0 and R69C[]=0x00.
 *  need R673[4]=1. (RESET_FIFO)
 *	need SW_RESET. (or raa279974_mipitx_csi_reset with FIFO_Reset).
 *  - if did not, No Long Packet
 *  read PIC_HEIGHT, it needs 9(8~12)ms.
 *  - if did not, LP11 error
 *  @endcode
 */
STATIC int raa279974_ops_core_s_power(struct v4l2_subdev *sd, int on)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	u16 target_height;
	int ret;
	
	bk_pr_debug("%s on:%d\n",__func__, on);

	if(state->is_dummy)
		return 0;

#if 0 /* BKFYI: we do not need the wait_field any more, 
         we will use sw_reset and field-even-num property on DTS */
	if(on && state->input == RAA279974_PORT_AFE) {
		/* wait field 1. see afe_field */
		raa279974_afe_wait_field(state, 1);
	}
#endif

	raa279974_mipitx_power(state, on);

	if(on && state->input == RAA279974_PORT_AFE) {
		/* BKFYI. without sw_reset() or mipitx_fifo_reset(), 
		   it does not generate LongPacket */
#if 1
		raa279974_sw_reset(state);
#else
		raa279974_mipitx_csi_reset(state, 0);
		raa279974_mipitx_csi_reset(state, 1);
#endif

		/* wait to solve LP11 */
		if(state->curr_norm & V4L2_STD_525_60)
			target_height = 480;
		else
			target_height = 576;
		/* Errata on raa279974. If "mipi_lane != 1", it reads 240. */
		if(state->lanes > 1)
			target_height /= 2;

		ret = raa279974_mipitx_wait_signal_until_target(state, 500, target_height);
		if(ret==0)
			raa279974_afe_print_field(state, __func__);
	}
#if 1
	/* BKNote: If you have a LP11 error on MIPI_CSI2 RX (ex:rcsi2_wait_phy_start),
		use the wait function here. For example,
	if(on && && state->input != RAA279974_PORT_AFE) {
		ret = raa279974_mipitx_wait_signal(state, 500);
		if(ret==0) {
			ret = raa279974_mipitx_wait_pic_height(state, 500);
			bk_pr_debug("pic_height:%d\n", ret);
		}
	}
	BKNote: If you have a LP11 error, check below registers.
		R675[7]=0			1:enable frame delay
		R69C[7:0]=0x00		number of frame delay
	*/
#endif
	return 0;
}


static const struct v4l2_subdev_core_ops raa279974_core_ops = {
	.reset = raa279974_ops_core_reset,
#if defined(CONFIG_VIDEO_ADV_DEBUG)
	.g_register = raa279974_ops_core_g_register,
	.s_register = raa279974_ops_core_s_register,
#endif
	.s_power	= raa279974_ops_core_s_power,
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
//						u32 status, bool *handled);
//  int (*subscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//				   struct v4l2_event_subscription *sub);
//  int (*unsubscribe_event)(struct v4l2_subdev *sd, struct v4l2_fh *fh,
//				 struct v4l2_event_subscription *sub);
//--------------------------------------------
};

/*
 * -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 * -----------------------------------------------------------------------------
 */

/**
 * raa279974_ops_s_routing
 *
 * @see .s_routing 
 * @code
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'  for AFE
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '0 -> 4 [1]'  for AHL, use 0~3.
 * @endcode
 */
STATIC int raa279974_ops_s_routing(struct v4l2_subdev *sd, u32 input, u32 output, u32 config)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(output != RAA279974_PORT_CSI2) {
		bk_pr_info("%s Invalid output:%d use:%d\n",__func__, output, RAA279974_PORT_CSI2);
		output = RAA279974_PORT_CSI2;
	}
	if(input >= RAA279974_PORT_MAX) {
		bk_pr_info("%s Invalid input:%d use:%d\n",__func__,input, RAA279974_PORT_CSI2);
		input = RAA279974_PORT_CSI2;
	}

	if(state->input == input) {
		bk_pr_debug("%s same input %d\n", __func__, input);
		return 0;
	}
	mutex_lock(&state->mutex);
	
	if(state->input == RAA279974_PORT_AFE) {
		state->input = input;
		if(state->is_dummy == 0) {
			raa279974_mipitx_csi_reset(state, 0);
			bk_pr_debug("%s AFE2AHL\n",__func__);
			WriteI2CS(client, raa279974_regs_mipi_AFE2AHL, 
					ARRAY_SIZE(raa279974_regs_mipi_AFE2AHL));
			raa279974_mipitx_csi_reset(state, 1);
		}
	}
	else if(input == RAA279974_PORT_AFE) {
		state->input = input;
		if(state->is_dummy == 0) {
			raa279974_mipitx_csi_reset(state, 0);
			bk_pr_debug("%s AHL2AFE\n",__func__);
			WriteI2CS(client, raa279974_regs_mipi_AHL2AFE,
					ARRAY_SIZE(raa279974_regs_mipi_AHL2AFE));
			raa279974_mipitx_csi_reset(state, 1);
		}
	}
	else {
		state->input = input;
	}

	mutex_unlock(&state->mutex);
	return 0;
}

/**
 * raa279974_ops_g_routing
 *
 * @see g_routing 
 * @code
 * command: v4l2-ctl -d /dev/v4l-subdev1 --g-routing
 *
 * example:
 *  0 -> 4 [1]
 * @endcode
 */
STATIC int raa279974_ops_g_routing(struct v4l2_subdev *sd, u32 *input, u32 *output, u32 *config)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);

	if(input==NULL
	|| output==NULL
	|| config==NULL) {
		pr_err("%s: FAIL\n", __func__);
		return -EINVAL;
	}

	*input = state->input;
	*output = RAA279974_CSI2_SOURCE;
	*config = 1;

	return 0;
}

/**
 * raa279974_ops_afe_g_std
 *
 * @see g_std 
 * @code
 * VIDIOC_G_STD
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-standard
 *
 * example:
 *  v4l2-ctl -d /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
 *  v4l2-ctl -d /dev/v4l-subdev1 -S
 *   Video Standard = 0x0000b000
 *	  NTSC-M/M-JP/M-KR
 * @endcode
 */
STATIC int raa279974_ops_afe_g_std(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);

	if(state->input != RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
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
 * @code
 * VIDIOC_S_STD
 * command
 *  v4l2-ctl -d /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
 * @endcode
 */
STATIC int raa279974_ops_afe_s_std(struct v4l2_subdev *sd, v4l2_std_id std)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);

	if(state->input != RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	state->curr_norm = std;

	bk_pr_debug("%s norm:%x %s\n", __func__,
		(unsigned int)state->curr_norm, 
		state->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");

	return 0;
}

/**
 * raa279974_ops_afe_querystd
 *
 * @see querystd 
 * 
 * @code
 * VIDIOC_QUERYSTD
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard
 * @endcode
 */
STATIC int raa279974_ops_afe_querystd(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	u32 signal;
	int ret;

	if(state->input != RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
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

	ret = raa279974_afe_status(state, &signal, std);
	if(ret==0 && signal==V4L2_IN_ST_NO_SIGNAL) {
		pr_debug("%s VDLoss 0x%llx->0x%x\n",__func__, *std, V4L2_STD_UNKNOWN);
		*std = V4L2_STD_UNKNOWN;
	}
unlock:
	mutex_unlock(&state->mutex);

	return ret;
}

/**
 * raa279974_ops_afe_g_tvnorms
 *
 * @see g_tvnorms 
 * @see VIDIOC_ENUMSTD
 * @code
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
 * v4l2-ctl -d /dev/v4l-subdev1 --list-standards
 * @endcode
 */
STATIC int raa279974_ops_afe_g_tvnorms(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);

	if(state->input != RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return -ENOIOCTLCMD;
	}
	*norm = V4L2_STD_ALL;
	return 0;
}

/**
 * raa279974_ops_g_input_status
 *
 * @see g_input_status 
 * @see VIDIOC_ENUMINPUT
 *
 * @code
 * caller rvin_enum_input() on rcar-v4l2.c
 * that is linked on vidioc_enum_input		= rvin_enum_input
 *
 * v4l2-ctl -n
 * v4l2-ctl -d /dev/video0 -n
 *
 * ioctl: VIDIOC_ENUMINPUT
 *	  Input		: 0
 *	  Name		: VIN4 output
 *	  Type		: 0x00000002 (Camera)
 *	  Audioset	: 0x00000000
 *	  Tuner		: 0x00000000
 *	  Standard	: 0x0000000000000000 ()
 *	  Status	: 0x00000000 (ok)
 *	  Capabilities: 0x00000000 (not defined)
 * @endcode
 */
STATIC int raa279974_ops_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	int ret;
	int chn;

	mutex_lock(&state->mutex);
	if(state->input == RAA279974_PORT_AFE)
		ret = raa279974_afe_status(state, status, NULL);
	else {
		if(state->input == RAA279974_PORT_CSI2)
			chn = 0;
		else
			chn = state->input;
		
		ret = raa279974_ahl_has_signal(state, chn);
		if(ret) *status = V4L2_IN_ST_NO_SIGNAL;
		else	*status = 0;
		ret = 0;
	}
	mutex_unlock(&state->mutex);

	bk_pr_debug("%s ret:%d status:0x%x\n", __func__, ret, *status);

	return ret;
}

/**
 * raa279974_ops_s_stream
 *
 * @param sd 
 * @param enable
 * @return
 *  0:success others:failed
 *
 * @see s_stream 
 *
 * @code
 * BKNote: Do not add
 *		  raa279974_mipitx_csi_reset(state,0);
 *		  raa279974_mipitx_csi_reset(state,1);
 *  It generates the below errors	 
 *	  rcar-csi2 feab0000.csi2: Transfer error, restarting CSI-2 receiver.
 *		  status:0d13a009 err_status:f005
 *		  status:555b9009 err_status:6
 *		  status:4573b009 err_status:f
 *
 *		  [15:12] overflow interrupt of asynchronous FIFO.
 *		  [3:0] SOTSYNCHS3..SOTSYNCHS0. non-synchronizable SOT during HS reception.
 * @endcode
 */
STATIC int raa279974_ops_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	int ret;

	bk_pr_debug("%s enable:%d\n", __func__, enable);

	mutex_lock(&state->mutex);
	state->streaming = enable;

	if(state->input == RAA279974_PORT_AFE) {
		if(enable) {
			/*All SD, 219ms on R389[]=0x10 => R69C */

			//---ret=raa279974_mipitx_wait_signal(state, 500); 
			//---if(ret==0) {
			//---	if(state->is_dummy == 0) {
			//---		ret = raa279974_mipitx_read_pic_height(state);
			//---		bk_pr_debug("pic_height:%d\n", ret);
			//---	}
			//---}
			//raa279972_mipitx_hvctr_sync(state, 1);
		}
		else {
			//raa279972_mipitx_hvctr_sync(state, 0);
		}
		mutex_unlock(&state->mutex);
		return 0;
	}

	/* for AHL */
	if(enable) {
		/* BKFYI (BK240221): It just reads PIC_HEIGHT, and prints the debug message.
		
			When I tested it with (R675[7]=0,R69C[7:0]=0x00),
			it reported 2808,400,456,880,4094 on 720P30.
			
			On rcar-csi2 case, it is acceptable, 
			because, rcar-csi2 fills 3 HW slot before it starts a capture,
			and make a sync on the next. See below messages.
			[  567.804204] rcsi2_wait_phy_start loop:7 PHCLM:d PHDLM:f00f lane_mask:f
			[  567.804210] raa279974_ops_s_stream enable:1    <====We are here!
			[  567.813548] vin4 Filling HW sequence:0 slot:0 
			[  567.813552] vin4 Filling HW sequence:0 slot:1 
			[  567.813554] vin4 Filling HW sequence:0 slot:2 
			[  567.813562] rcar-vin e6ef4000.video: Starting to capture
			[  567.813595] rvin_start_streaming:1707 Master CHSEL:0x3
			[  567.814536] rcsi2_s_stream enable:1 stream_count:1
			[  567.899684] rcar-vin e6ef4000.video: Capture start synced! slot:0 field:1
			[  567.899697] vin4 Filling HW sequence:1 slot:0 
			[  567.932939] vin4 Filling HW sequence:2 slot:1 
			[  567.966271] vin4 Filling HW sequence:3 slot:2 
			[  567.999602] vin4 Filling HW sequence:4 slot:0 
			[  568.032933] vin4 Filling HW sequence:5 slot:1 
			[  568.066266] vin4 Filling HW sequence:6 slot:2 
			...
		  If you use other MIPI_CSI2 RX, and need a good frame, use a wait function.
		  For example,
			ret = raa279974_mipitx_wait_signal(state, 500);
			if(ret==0) {
				ret = raa279974_mipitx_wait_pic_height(state, 500);
				bk_pr_debug("%s pic_height:%d\n", __func__, ret);
			}
		*/
		ret = raa279974_mipitx_read_pic_height(state); /* it returns pic_height */
		bk_pr_debugxx("%s PIC_HEIGHT=%d\n", __func__, ret);
	}
	/* BKFYI (240222): Below is an example to power-up and power-down mipi lane.
		If your MIPI_CSI2 RX does not check the LP11, we can use below code.
		On RCAR, do not use this code.
		ret = raa279974_mipitx_stream(state, enable);
	*/
	mutex_unlock(&state->mutex);
	return 0;
}

/**
 * raa279974_ops_g_frame_interval
 *
 * @param sd 
 * @param fi
 * @return
 *  0:success others:failed
 *
 * @see g_frame_interval
 * @see format: --get-subdev-fps [<pad>]
 * @see VIDIOC_SUBDEV_G_FRAME_INTERVAL
 * @code
 * command
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fps [<pad>]
 * @endcode
 */
STATIC int raa279974_ops_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	int chn;

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	if(fi->pad == RAA279974_PORT_AFE) {
		// check state->input.
		if(state->input != RAA279974_PORT_AFE) {
			print_invalid_cmd_on_current_input(state, __func__);
			return -EINVAL;
		}
		if(state->curr_norm & V4L2_STD_525_60) {
			fi->interval.numerator = 100; 
			fi->interval.denominator = 6000;
		}
		else {
			fi->interval.numerator = 100;
			fi->interval.denominator = 5000;
		}
		bk_pr_debug("In %s @%d/%d\n", __func__,
			fi->interval.numerator,
			fi->interval.denominator);
		return 0;
	}

	chn = fi->pad; 
	if(fi->pad > RAA279974_PORT_CSI2)
		chn = RAA279974_PORT_CSI2;

	/* for AHL */

	fi->interval.numerator = state->m_fi[chn].interval.numerator;
	fi->interval.denominator = state->m_fi[chn].interval.denominator;

	bk_pr_debug("%s Pad%d @%d/%d\n", __func__, chn,
		fi->interval.numerator,
		fi->interval.denominator);

	if((fi->interval.denominator % 100) == 0) {
		fi->interval.numerator /= 100;
		fi->interval.denominator /= 100;
	}

	if(state->is_dummy)
		return 0;

	/* debug routine */
	if(chn < RAA279974_PORT_CSI2) {
		if (raa279974_ahl_has_signal(state, chn)) {
			bk_pr_debug("%s ch%d No Signal\n", __func__, chn);
			return -ENOLINK;
		}
	}
	return 0;
}

/**
 * set frame per sec on current resolution.
 *
 * @param sd
 * @param fi
 * @return
 *  0:success others:failed
 *
 * @see s_frame_interval
 * @see format:  --set-subdev-fps pad=<pad>,fps=<fps>
 * @see VIDIOC_SUBDEV_S_FRAME_INTERVAL
 *
 * @code
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=30
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=59.94
 *
 * or 
 * media-ctl -V command with fps
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none @1/30]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none @1/60]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1920x1080 field:none @1/30]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none @100/5994]" 
 *
 * BKFYI:
 *  it will change FPS on the current format.
 *  If you set 60fps on 1080P30, it will be failed.
 * @endcode
 */
STATIC int raa279974_ops_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	u32 numerator,denominator;
	u32 old_numerator, old_denominator; 
	int ret;
	int chn;
	struct v4l2_mbus_framefmt *p_format;
	struct v4l2_fract *p_interval;
	int new_vid_format;

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}
	bk_pr_debug("%s pad:%d %d/%d\n",__func__,
		fi->pad,
		fi->interval.numerator,fi->interval.denominator);

	if(state->input == RAA279974_PORT_AFE) {
		/* you can not use s_frame_interval on CVBS */
		print_invalid_cmd_on_current_input(state, __func__);
		return -ENOIOCTLCMD;
	}
	if(fi->pad == RAA279974_PORT_AFE || fi->pad > RAA279974_PORT_CSI2) {
		/* you can not use s_frame_interval on CVBS */
		bk_pr_err("%s Invalid pad:%d\n", __func__, fi->pad);
		return -EINVAL;
	}

	/* convert 1000/59940 or 1001/6000 to 100/5994 */
	raa279974_convert_interval_100(fi, &numerator, &denominator);

	//bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
	//	fi->interval.numerator,
	//	fi->interval.denominator,
	//	numerator,
	//	denominator);

	chn = fi->pad;
	p_format   = &state->m_format[chn];
	p_interval = &state->m_fi[chn].interval;

	if(p_interval->numerator == 1) {
		old_numerator = p_interval->numerator * 100;
		old_denominator = p_interval->denominator * 100;
	}
	else {
		old_numerator = p_interval->numerator;
		old_denominator = p_interval->denominator;
	}

	if(numerator == old_numerator
	&& denominator == old_denominator) {
		bk_pr_debug("%s skip same fps %d/%d\n", 
			__func__, fi->interval.numerator, fi->interval.denominator);
		return 0;
	}

	/* BKFYI: we do not support 60 on 1080P
		On 1280x720, it supports 30, 60, 59.94Hz
		On 1920x1080, it supports 30Hz
	*/
	if(p_format->width==1280 && p_format->height==720) {
		if(denominator == 3000)
			/* BKFYI We can not support 720P30_74MHz with this method.
			 * use '--set-dv-bt-timings' if you want 720P30_74MHz.
			 */
			new_vid_format = AHL_VIDEO_ID_1280X720P30_37M;
		else if(denominator == 6000)
			new_vid_format = AHL_VIDEO_ID_1280X720P60;
		else if(denominator == 5994) 
			new_vid_format = AHL_VIDEO_ID_1280X720P59_94;
		else {
			bk_pr_err("%s ch%d Err %d/%d on %dx%d\n",
				__func__, chn,
				numerator,denominator,
				state->m_format[chn].width, state->m_format[chn].height);
			return -EINVAL;
		}
	} else if(p_format->width==1920 && p_format->height==1080) {
		if(denominator == 3000)
			new_vid_format = AHL_VIDEO_ID_1920X1080P30;
		else {
			bk_pr_err("%s ch%d Err %d/%d on %dx%d\n",
				__func__, fi->pad,
				numerator,denominator,
				state->m_format[chn].width, state->m_format[chn].height);
			return -EINVAL;
		}
	}
	else {
		bk_pr_err("%s ch%d Err %d/%d on %dx%d\n",
			__func__, fi->pad,
			numerator,denominator,
			state->m_format[chn].width, state->m_format[chn].height);
		return -EINVAL;
	}

	if(state->vid_format[chn] == new_vid_format) {
		bk_pr_debug("%s ch%d skip same vid_format:%d\n", __func__, chn, new_vid_format);
		return 0;
	}

	state->vid_format[chn] = new_vid_format;
	set_timings_fi_format(state, chn);
	
	/* broadcast to each channel */
	if(chn == RAA279974_CSI2_SOURCE) {
		int i;
		for(i=0; i < 4; i++) {
			state->vid_format[i] = state->vid_format[RAA279974_CSI2_SOURCE];
			set_timings_fi_format(state, i);
		}
	}

	ret = raa279974_mipi_update_ahl(state, chn, __func__);
	return ret;
}


/*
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

/**
 * query dv_timings.
 *
 * @param sd 
 * @param timings
 * @return
 *  0:success others:failed
 *
 * @see query_dv_timings
 * @code
 * command
 *  v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
 *
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings query
 *
 *
 * media-ctl --get-dv "'raa279974 0-003d AHL':4"
 *  executes
 *	  raa279974_ops_query_dv_timings and
 *	  raa279974_ops_g_dv_timings
 *
 * return 
 *  -ENODATA: Digital video timings are not supported for this input or output.
 *  -ENOLINK: No timings could be detected because no signal was found.
 *  -ENOLCK: The signal was unstable and the hardware could not lock on to it.
 *  -ERANGE: Timings were found, but they are out of range of the hardware capabilities.
 *  0
 *
 * It will check state->input.
 * If you want to chenge state->input, use
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '0 -> 4[1]'
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 4[1]'
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '2 -> 4[1]'
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '3 -> 4[1]'
 * the default for AHL is 
 * v4l2-ctl -d /dev/v4l-subdev1 --s-routing '4 -> 4[1]'
 * 
 * example
 * # v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
 *  	Active width: 1280
 *  	Active height: 720
 *  	Total width: 1650
 *  	Total height: 750
 *  	Frame format: progressive
 *  	Polarities: +vsync +hsync
 *  	Pixelclock: 37125000 Hz (30.00 frames per second)
 *  	Horizontal frontporch: 110
 *  	Horizontal sync: 40
 *  	Horizontal backporch: 220
 *  	Vertical frontporch: 5
 *  	Vertical sync: 5
 *  	Vertical backporch: 20
 *  	Standards: CTA-861
 *  	Flags: framerate is reduced by 1/1.001
 *
 * For CCH.
 *	If state->input < RAA279974_PORT_CSI2, check individual channel.
 *		It it was CCH_UNKNOWN, raa279974_cch_reinit()
 *		If it was 9971_testpattern, remove 9971_testpattern and re-check.
 * @endcode
 */

STATIC int raa279974_ops_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	int ret;
	int chn; 
	int index;
	int cch_reinited =0;
	
	if (!timings) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

	if(state->input == RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	if(state->is_dummy) {
		ret = raa279974_fill_dv_timings_wo_pixelclock(sd, RAA279974_PORT_CSI2, timings);
		if(ret)
			bk_pr_err("%s ch%d fail raa279974_fill_dv_timings_wo_pixelclock\n",
				__func__, RAA279974_PORT_CSI2);
			/* Note: Return 0 for the future action, ex, s_frame_interval */
		return 0;
	}

	chn = state->input;
	if(chn < RAA279974_PORT_CSI2) {
		if(state->cch[chn] == CCH_UNKNOWN) {
			/* re-init CCH */
			ret = raa279974_cch_reinit(state, chn);
			cch_reinited = 1; /* do not check 9971 testpattern again */
			if(ret==0)
				raa279974_ahl_ch_calib(state, chn);
			raa279974_check_and_set_testpattern(state);
		}

		if(state->cch[chn] == CCH_DISABLED) {
			/* without CCH, we can read only hTotal and vTotal on AHL decoder.
			It cannot distinguish 720P30_37M, 720P60, 720P59.94.
				720P30_37M	1650x750		AHL_VIDEO_ID_1280X720P30_37M
				720P60 		1650x750		AHL_VIDEO_ID_1280X720P60
				1080P30		2200x1125		AHL_VIDEO_ID_1920X1080P30
				720P59.94	1650x750		AHL_VIDEO_ID_1280X720P59_94
				720P30_74M	3300x750		AHL_VIDEO_ID_1280X720P30_74M
			*/
			/* If it is unlock, return ENOLCK. */
			ret = raa279974_ahl_has_signal(state, chn);
			if(ret)
				return -ENOLCK;
			/* if it is locked, return current video info. */
			index = state->vid_format[chn];
			memset(timings, 0, sizeof(struct v4l2_dv_timings));
			*timings = raa279974_ahl_video_standards[index].timings;
			return 0;
		}

		if(state->cch[chn] != CCH_ENABLED) {
			/* No Link */
			return -ENOLINK;
		}

		ret = raa279974_SIL9135_read_video_size(state, chn);
		if(ret) {
			raa279971_set_testpattern(state, chn, 1);
			return -ENOLCK;
		}
		
		if(cch_reinited == 0
		&& raa279971_is_testpattern(state, chn)) {
			/* BKFYI recover testpattern to normal */
			raa279971_remove_testpattern(state, chn);
			
			ret  = raa279971_wait_signal(state, 100, chn);
			if(ret) {
				raa279971_set_testpattern(state, chn, 1);
				return -ENOLCK;
			}
			raa279971_read_video_size(state, chn);
			
			ret = raa279974_ahl_wait_signal(state, chn, 200);
			if(ret) {
				bk_pr_debug("%s ch%d Video Lock wait failed...\n",__func__, chn);
				raa279974_check_and_set_testpattern(state);
				return -ENOLCK;
			}
			raa279974_ahl_ch_calib(state, chn);
		}
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	/* if input was RAA279974_PORT_CSI2 that for broadcast, it uses CH0 */
	if(state->input == RAA279974_PORT_CSI2)
		chn = 0;
	
	if (raa279974_ahl_has_signal(state, chn)) {
		bk_pr_debugxx("%s NoSignal!\n",__func__);
		return -ENOLCK; //or -ENOLINK;
		
		/** BKFYI.
		 *
		 * @code
		 * If it is failed, and return 0, it will report below messages.
		 *  v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
		 *  [   62.081009] raa279974_query_dv_timings NoSignal!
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
		 * If it was "state->input==5", and return -ENOIOCTLCMD,
		 *  VIDIOC_QUERY_DV_TIMINGS: failed: Inappropriate ioctl for device
		 * @endcode
		 */
	}
	bk_pr_debug("%s FoundSignal at input:%d\n",__func__, state->input);

	index = raa279971_get_video_index(state, chn);
	*timings = raa279974_ahl_video_standards[index].timings;
	return 0;
}

/**
 * g_dv_timings
 *
 * @param sd
 * @param timings
 * @return
 *  0:success others:failed
 *
 * @see VIDIOC_G_DV_TIMINGS
 * @code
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
 * @endcode
 */
STATIC int raa279974_ops_g_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);

	if(state->input == RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return -ENOIOCTLCMD;
	}
	bk_pr_debug("%s\n",__func__);

	*timings = state->m_timings[state->input];
	return 0;
}

/**
 * Set DV TIMINGS
 *
 *  update all chn and RAA279974_PORT_CSI2
 * @see s_dv_timings
 * @see VIDIOC_S_DV_TIMINGS
 * @code
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=[0..4]
 * @endcode
 */
STATIC int raa279974_ops_s_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	struct v4l2_bt_timings *bt;
	int chn;
	int ret;
	int new_vid_format;
	
	if (!timings) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}
	if(state->input == RAA279974_PORT_AFE) {
		print_invalid_cmd_on_current_input(state, __func__);
		return -ENOIOCTLCMD;
	}

	bk_pr_debug("%s %dx%d%s %lldHz HFPorch:%d\n",__func__,
		timings->bt.width, timings->bt.height,
		timings->bt.interlaced ? "I":"P",
		timings->bt.pixelclock,
		timings->bt.hfrontporch);

	bt = &timings->bt;

	if(bt->width==1280 && bt->height==720) {
		if(bt->pixelclock == 37125000)
			new_vid_format = AHL_VIDEO_ID_1280X720P30_37M;
		else if(bt->pixelclock == 74250000) {
			if(bt->hfrontporch == 1760)
				new_vid_format = AHL_VIDEO_ID_1280X720P30_74M;
			else
				new_vid_format = AHL_VIDEO_ID_1280X720P60;
		} else if(bt->pixelclock == 74176000) {
			new_vid_format = AHL_VIDEO_ID_1280X720P59_94;
		} else { 
			bk_pr_err("%s Err %lldHz on %dx%d\n",
				__func__,
				bt->pixelclock,
				bt->width, bt->height);
			return -EINVAL;
		}
	} else if(bt->width==1920 && bt->height==1080) {
		if(bt->pixelclock == 74250000) {
			new_vid_format = AHL_VIDEO_ID_1920X1080P30;  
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

	if(state->input == RAA279974_PORT_CSI2) {
		for(chn=0; chn <= 4; chn++) {
			state->vid_format[chn] = new_vid_format;
			set_timings_fi_format(state, chn);
			/* for debug */
			state->m_timings[chn] = *timings;
			state->m_format[chn].width = bt->width;
			state->m_format[chn].height = bt->height;
		}
	}
	else {
		chn = state->input;
		state->vid_format[chn] = new_vid_format;
		set_timings_fi_format(state, chn);
		/* for debug */
		state->m_timings[chn] = *timings;
		state->m_format[chn].width = bt->width;
		state->m_format[chn].height = bt->height;
	}

	ret = raa279974_mipi_update_ahl(state, RAA279974_PORT_CSI2, __func__);
	return ret;
}

/**
 * raa279974_ops_g_mbus_config
 *
 * @param sd
 * @param cfg
 * @return
 *  0:success others:failed
 *
 * @see g_mbus_config: get supported media bus configurations
 * @code
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev1 --g-mbus
 *
 * If s_mbis was --s-mbus '5 767'
 * g_mbus return
 *   CSI2_DPHY noncontinuous vc0 vc1 vc2 vc3 1,2,3,4lanes
 *
 * do not update un-used items.
 * @endcode
 */
STATIC int raa279974_ops_g_mbus_config(struct v4l2_subdev *sd,
					struct v4l2_mbus_config *cfg)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);

	memset(cfg, 0, sizeof(struct v4l2_mbus_config));

	cfg->type = V4L2_MBUS_CSI2_DPHY;
	cfg->flags = 0;

	switch(state->clock) {
	case 1:
		cfg->flags = V4L2_MBUS_CSI2_CONTINUOUS_CLOCK;
		break;
	case 2:
		cfg->flags = V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;
		break;
	default:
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
 * raa279974_ops_s_mbus_config
 *
 * @param sd
 * @param cfg
 * @return
 *  0:success others:failed
 * 
 * @see s_mbus_config: set a certain media bus configuration. 
 * @code
 * mbus_config is defined as
 *	  type flags
 *  type = 0:Unknown 1:Parallel, 2:BT656,.. 5:CSI2_DPHY. 
 *  flags on CSI2   = [9:8]:CLOCK, [7:4]:VC, [3..0]:LANE
 *
 * command
 * v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 767'	0x2FF for 4CH+4Lane
 * v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 755'	0x2F3 for 4CH+2Lane
 *
 * v4l2_mbus_type is changed from Yocto 4.1.0.
 * see include/media/v4l2-mediabus.h
 *-----OLD Yocto 3.21.0
 *   enum v4l2_mbus_type {
 *		V4L2_MBUS_PARALLEL,
 *		V4L2_MBUS_BT656,
 *		V4L2_MBUS_CSI1,
 *		V4L2_MBUS_CCP2,
 *		V4L2_MBUS_CSI2,  <====#4
 *   };
 *-----NEW Yocto 4.1.0
 *   enum v4l2_mbus_type {
 *		V4L2_MBUS_UNKNOWN,
 *		V4L2_MBUS_PARALLEL,
 *		V4L2_MBUS_BT656,
 *		V4L2_MBUS_CSI1,
 *		V4L2_MBUS_CCP2,
 *		V4L2_MBUS_CSI2_DPHY,  <====#5
 *		V4L2_MBUS_CSI2_CPHY,
 *   }; 
 *
 *---OLD type on Yocto 3.21.0
 *   --s-mbus '4 1'   for 1lane
 *   --s-mbus '4 3'   for 2lane
 *   --s-mbus '4 767' for NONCONTINUOUS_CLOCK, 4CH, 4LANE
 *
 *---New type from Yocto 4.1.0
 *  --s-mbus '5 1'   for 1lane
 *  --s-mbus '5 3'   for 2lane(0x003)
 *  --s-mbus '5 15'  for 4lane(0x00F)
 *  --s-mbus '5 16'  for vc0
 *  --s-mbus '5 240'  for vc3,vc2,vc1,vc0(0x0F0)
 *  --s-mbus '5 512'  for non-continuous clock(0x200)
 *  --s-mbus '5 767'  for non-continuous 4ch 4lane(0x2FF)
 *
 * --New type from 4/3/2034 in Yocto 5.9.0
 *   We can receive hexadecimal on 2nd parameter
 *   We will not update if input item was not defined.
 *
 * For Lane
 *  --s-mbus '5 0x1' for 1lane
 *  --s-mbus '5 0x3' for 2lanes(Lane1+Lane2) 
 *  --s-mbus '5 0xF' for 4lanes(Lane1+Lane2+Lane3+Lane4)
 *
 * For VC
 *  --s-mbus '5 0x10' for vc0
 *  --s-mbus '5 0xF0' for vc0,vc1,vc2,vc4
 *
 * For CLOCK
 *  --s-mbus '5 0x100' for continus clock
 *  --s-mbus '5 0x200' for non-continus clock
 *
 * For non-continus, 4CH, 4Lane 
 *  --s-mbus '5 0x2FF'
 *  --s-mbus '5 767'
 *
 * do not update un-used items.
 * @endcode
 */
STATIC int raa279974_ops_s_mbus_config(struct v4l2_subdev *sd,const struct v4l2_mbus_config *cfg)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	int old_lanes = state->lanes;
	int old_vc = state->vc;

	bk_pr_debug("s_mbus type:0x%x flags:0x%x\n", cfg->type, cfg->flags); 

	if(cfg->type != V4L2_MBUS_CSI2_DPHY) {
		bk_pr_err("%s s_mbus Err NOT CSI2_DPHY\n",__func__);
		return 0;
	}

	if(cfg->flags & V4L2_MBUS_CSI2_CONTINUOUS_CLOCK)
		state->clock = 1;
	else if(cfg->flags & V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK)
		state->clock = 2;
	/* else BK230403 DO NOT UPDATE state->clock ! */

	if(cfg->flags & V4L2_MBUS_CSI2_CHANNELS) {
		state->vc = 0x00;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_0)  state->vc |= 0x01;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_1)  state->vc |= 0x02;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_2)  state->vc |= 0x04;
		if(cfg->flags & V4L2_MBUS_CSI2_CHANNEL_3)  state->vc |= 0x08;
	}

	if(cfg->flags & V4L2_MBUS_CSI2_LANES) {
		state->lanes = 1;
		if(cfg->flags & V4L2_MBUS_CSI2_2_LANE)  state->lanes++;
		if(cfg->flags & V4L2_MBUS_CSI2_3_LANE)  state->lanes++;
		if(cfg->flags & V4L2_MBUS_CSI2_4_LANE)  state->lanes++;
		
		//if(old_value != state->lanes) {
		//	raa279974_download_init_tables(state);
		//	raa279974_set_pixelrate(&state->sd, state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock);
		//	raa279974_set_mipitx_pll(state);
		//	raa279974_mipitx_csi_reset(state,0);
		//	raa279974_mipitx_csi_reset(state,1);
		//}
	}
	bk_pr_debug("%s cfg->flags:0x%x vc:0x%x lanes:%d\n",
		__func__,cfg->flags, state->vc, state->lanes);

#if 1
	if(old_lanes != state->lanes
	|| old_vc != state->vc) {
			raa279974_download_init_tables(state);
			raa279974_set_pixelrate(&state->sd, state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock);
			raa279974_set_mipitx_pll(state);
			raa279974_mipitx_csi_reset(state,0);
			raa279974_mipitx_csi_reset(state,1);
	}
#endif

	return 0;
}

/*
 * kernel(v4.18) provides s_routing, but, not g_routing.
 *                        g_mbus_config and s_mbus_config.
 */
static const struct v4l2_subdev_video_ops raa279974_video_ops = {
	.s_routing		= raa279974_ops_s_routing,
#if 1 //extension with meta-vspauto layer.
	.g_routing		= raa279974_ops_g_routing,
#endif
	.g_std			= raa279974_ops_afe_g_std,
	.s_std			= raa279974_ops_afe_s_std,
	.querystd		 = raa279974_ops_afe_querystd,
	.g_tvnorms		= raa279974_ops_afe_g_tvnorms,
	.g_input_status   = raa279974_ops_g_input_status,
	.s_stream		 = raa279974_ops_s_stream,
	.g_frame_interval = raa279974_ops_g_frame_interval,
	.s_frame_interval = raa279974_ops_s_frame_interval,
	.s_dv_timings	 = raa279974_ops_s_dv_timings,
	.g_dv_timings	 = raa279974_ops_g_dv_timings,
	.query_dv_timings = raa279974_ops_query_dv_timings,
#if 1 //extension with meta-vspauto layer.
	//TODO use get_mbus_config() set_mbus_config() on "struct v4l2_subdev_pad_ops"
	.g_mbus_config	= raa279974_ops_g_mbus_config,
	.s_mbus_config	= raa279974_ops_s_mbus_config,
#endif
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

/*
 * -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 * -----------------------------------------------------------------------------
 */

/**
 * raa279974_ops_enum_mbus_code
 *
 * @param sd
 * @param cfg
 * @param code
 * @return
 *  0:success others:failed
 * 
 * @see enum_mbus_code
 * @see VIDIOC_SUBDEV_ENUM_MBUS_CODE
 * @code
 * command:
 *  --list-subdev-mbus-codes <pad>
 * example:
 * v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-mbus-codes
 *  ioctl: VIDIOC_SUBDEV_ENUM_MBUS_CODE (pad=0)
 *    0x2006: MEDIA_BUS_FMT_UYVY8_2X8
 *    0x200f: MEDIA_BUS_FMT_UYVY8_1X16
 * @endcode
 */
STATIC int raa279974_ops_enum_mbus_code(struct v4l2_subdev *sd,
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
	//  MIPI_TX can support RGB, but AHL cannot.
	//  So, driver will not support RGB.
	//---else if(code->index == 2)
	//---	code->code = MEDIA_BUS_FMT_RGB888_1X24;
	else
		return -EINVAL;
	return 0;
}

/**
 * raa279974_ops_enum_frame_size
 *
 * @param sd
 * @param cfg
 * @param fse
 * @return
 *  0:success others:failed
 * 
 * @see enum_frame_size
 * @see VIDIOC_ENUM_FRAMESIZES
 * @code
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
 * @endcode
 */
STATIC int raa279974_ops_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	struct v4l2_dv_timings timings;
	int index = fse->index;

	if(state->input == RAA279974_PORT_AFE) {
		switch(fse->index) {
		case 0:	
			index = AHL_VIDEO_ID_720X480I60;
			break;
		case 1:	
			index = AHL_VIDEO_ID_720X576I50;
			break;
		default:
			return -EINVAL;
		}
	}

	if(index >= AHL_VIDEO_ID_MAX)
		return -EINVAL;

	timings = raa279974_ahl_video_standards[index].timings;

	fse->min_width = timings.bt.width;
	fse->max_width = timings.bt.width;
	fse->min_height = timings.bt.height;
	fse->max_height = timings.bt.height;

	return 0;
}

/**
 * raa279974_ops_enum_frame_interval
 *
 * @param sd
 * @param cfg
 * @param fie
 * @return
 *  0:success others:failed
 * 
 * @see .enum_frame_interval
 * @see VIDIOC_ENUM_FRAMEINTERVALS
 * @code
 * commend: 
 *	--list-subdev-frameintervals pad=<pad>,width=<w>,height=<h>,code=<code>
 *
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
 * @endcode
 */
STATIC int raa279974_ops_enum_frame_interval(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_frame_interval_enum *fie)
{
	struct raa279974_state *state = v4l2_get_subdevdata(sd);
	struct v4l2_dv_timings timings;
	int index = fie->index;

	if(state->input == RAA279974_PORT_AFE) {
		switch(fie->index) {
		case 0:
			index = AHL_VIDEO_ID_720X480I60;
			break;
		case 1:
			index = AHL_VIDEO_ID_720X576I50;
			break;
		default:
			return -EINVAL;
		}
	}

	if(index >= AHL_VIDEO_ID_MAX)
		return -EINVAL;

	timings = raa279974_ahl_video_standards[index].timings;
	
	fie->interval.numerator = raa279974_ahl_video_standards[index].numerator;
	fie->interval.denominator = raa279974_ahl_video_standards[index].denominator;

	return 0;
}


/**
 * raa279974_ops_get_format
 *
 * @param sd
 * @param cfg
 * @param sdformat
 * @return
 *  0:success others:failed
 *
 * @see get_fmt get output format
 * @see VIDIOC_G_FMT
 * @see VIDIOC_SUBDEV_G_FMT
 * @code
 * command: 
 *	media-ctl --get-v4l2 "'raa279974 0-003d AHL':4"
 *	  [fmt:UYVY8_2X8/1280x720@1/30 field:none colorspace:smpte170m]
 *
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 4
 *	  ioctl: VIDIOC_SUBDEV_G_FMT (pad=4)
 *		  Width/Height	  : 1280/720
 *		  Mediabus Code	 : 0x2006 (MEDIA_BUS_FMT_UYVY8_2X8)
 *		  Field			 : None
 *		  Colorspace		: SMPTE 170M
 *		  Transfer Function : Default (maps to Rec. 709)
 *		  YCbCr/HSV Encoding: Default (maps to ITU-R 601)
 *		  Quantization	  : Default (maps to Limited Range)
 *
 * To read the front video information, use pad number 0..3
 *  root@v3x:~# dmesg -c
 *  root@v3x:~# v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 0
 *  ioctl: VIDIOC_SUBDEV_G_FMT (pad=0)
 *		  Width/Height	  : 1280/720
 *		  Mediabus Code	 : 0x2006 (MEDIA_BUS_FMT_UYVY8_2X8)
 *		  Field			 : None
 *		  Colorspace		: SMPTE 170M
 *		  Transfer Function : Default (maps to Rec. 709)
 *		  YCbCr/HSV Encoding: Default (maps to ITU-R 601)
 *		  Quantization	  : Default (maps to Limited Range)
 *  root@v3x:~# dmesg -c
 *  [ ] raa279974_ops_get_format Active pad:0
 *  [ ] SIL9135 ch0 Input 1280x720 74*2MHz 8bit
 *  [ ] 9971 ch0 1280x720@60 74MHz total:1650x750 on 8bit BUS
 *  [ ] 9974 ch0 total:1649x750 on 8bit BUS
 *  [ ] raa279974_ops_get_format 1280x720 UYVY_2X8 NONE:1 + input_pad:0 4Lane @100/6000
 *  root@v3x:~#   
 *  root@v3x:~# v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 2
 *  ioctl: VIDIOC_SUBDEV_G_FMT (pad=2)
 *		  Width/Height	  : 1920/1080
 *		  Mediabus Code	 : 0x2006 (MEDIA_BUS_FMT_UYVY8_2X8)
 *		  Field			 : None
 *		  Colorspace		: SMPTE 170M
 *		  Transfer Function : Default (maps to Rec. 709)
 *		  YCbCr/HSV Encoding: Default (maps to ITU-R 601)
 *		  Quantization	  : Default (maps to Limited Range)
 *  root@v3x:~# dmesg -c
 *  [ ] raa279974_ops_get_format Active pad:2
 *  [ ] SIL9135 ch2 Input 1920x1080 74*2MHz 8bit
 *  [ ] 9971 ch2 1920x1080@30 74MHz total:2200x1125 on 8bit BUS
 *  [ ] 9974 ch2 total:2199x1125 on 8bit BUS
 *  [ ] raa279974_ops_get_format 1920x1080 UYVY_2X8 NONE:1 + input_pad:0 4Lane @100/3000
 *  
 *  root@v3x:~# v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 3
 *  ioctl: VIDIOC_SUBDEV_G_FMT (pad=3)
 *		  Width/Height	  : 1920/1080
 *		  Mediabus Code	 : 0x2006 (MEDIA_BUS_FMT_UYVY8_2X8)
 *		  Field			 : None
 *		  Colorspace		: SMPTE 170M
 *		  Transfer Function : Default (maps to Rec. 709)
 *		  YCbCr/HSV Encoding: Default (maps to ITU-R 601)
 *		  Quantization	  : Default (maps to Limited Range)
 *  root@v3x:~# dmesg -c
 *  [] raa279974_ops_get_format Active pad:3
 *  [] raa279974_SIL9135_read_video_size Err DE CLK PCLK
 *  [] 9971 ch3 0x0@0 0MHz total:0x0 on 8bit BUS
 *  [] 9974 ch3 total:2200x1125 on 8bit BUS
 *  [] raa279974_ops_get_format 1920x1080 UYVY_2X8 NONE:1 + input_pad:0 4Lane @100/3000
 * @endcode
 */
STATIC int raa279974_ops_get_format(struct v4l2_subdev *sd,
			struct v4l2_subdev_pad_config *cfg,
			struct v4l2_subdev_format *sdformat)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	struct v4l2_mbus_framefmt *mbusformat;
	int chn = sdformat->pad;
	int ret;

	bk_pr_debug("%s %s pad:%d\n", __func__,
			sdformat->which ? "Active": "Try",
			sdformat->pad);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}

	if(state->is_dummy) {
		sdformat->format = state->m_format[chn];
		print_fmt_input_mbus(state, __func__, chn);

#ifdef SKIP_MULTI_FORMAT
		if(chn != RAA279974_CSI2_SOURCE)
			/* only port4 can have a correct return value */
			return -EINVAL;
#endif
#if 1	//PseudoFrame
		if(state->PseudoFrame) {
			sdformat->format.width += 4;
			sdformat->format.height *= state->PseudoFrame;
		}
#endif
		return 0;
	}

	/* For debug, read HW and print current video informations */
	if(chn <= RAA279974_PORT3_AHL) {
		/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
		if(state->cch[chn] == CCH_ENABLED) {
			if(state->vid_source[chn] == 1) {
				raa279974_SIL9135_read_video_size(state, chn);
				if(state->vid_media[chn] == 2)
					raa279971_mipirx_read_video_size(state, chn);
			}
			raa279971_read_video_size(state, chn);
		}
		ret = raa279974_ahl_has_signal(state, chn);
		if(ret==0)
			raa279974_ahl_print_video_size(state, chn);
	}

	sdformat->format = state->m_format[chn];
	print_fmt_input_mbus(state, __func__, chn);
#ifdef SKIP_MULTI_FORMAT
	if(chn != RAA279974_CSI2_SOURCE)
		/* only port4 can have a correct return value */
		return -EINVAL;
#endif
#if 1	//PseudoFrame
	if(state->PseudoFrame) {
		sdformat->format.width += 4;
		sdformat->format.height *= state->PseudoFrame;
	}
#endif
	return 0;
}

/**
 * raa279974_ops_set_format
 *
 * @param sd
 * @param cfg
 * @param sdformat
 * @return
 *   0:success others:failed
 *
 * @see set_fmt set output format.
 * @code
 * VIDIOC_S_FMT
 * command: 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1920x1080 field:none]" 
 *
 * with fps
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none @1/30]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none @1/60]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1920x1080 field:none @1/30]" 
 *	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1280x720 field:none @100/5994]" 
 *
 * If user using [... @1/30], it executes two ops.
 *  raa279974_ops_set_format() and then,
 *  raa279974_ops_s_frame_interval()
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
 *  v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=30
 *  media-ctl -V "'raa279974 0-003d AHL':5 [fmt:UYVY8_2X8/1280x720 field:none]
 *
 *
 * For PseudoFrame,
 *	We need to add 8Byte header, Add 4 pixels on UYVY.
 *  And need a total merged height.
 *
 * 	For 4CH video will use 1CH+4LANE
 *		v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0x21f'  
 *		media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1284x2880 field:none]" 
 *
 * 	For 2CH video will use 1CH+2LANE
 *		v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0x213'  
 *		media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_2X8/1284x1440 field:none]" 
 * 	and need 1CH.
 * @endcode
 */
 STATIC int raa279974_ops_set_format(struct v4l2_subdev *sd,
				struct v4l2_subdev_pad_config *cfg,
				struct v4l2_subdev_format *sdformat)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);
	struct v4l2_mbus_framefmt *p_format;
	struct v4l2_fract *p_interval;
	int vid_format;
	int chn;
	int ret;
	__u32 req_width, req_height;
	int req_PseudoFrame = 0;
	
	bk_pr_debug("%s %s pad:%d %dx%d code:0x%x field:0x%x\n",
		__func__,
		sdformat->which ? "Active": "Try",
		sdformat->pad,
		sdformat->format.width, sdformat->format.height,
		sdformat->format.code, sdformat->format.field);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		p_format = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *p_format;
		return 0;
	}

	if(sdformat->format.code != MEDIA_BUS_FMT_UYVY8_1X16
	&& sdformat->format.code != MEDIA_BUS_FMT_UYVY8_2X8) {
		bk_pr_err("%s Invalid code (0x%04x)\n", __func__, sdformat->format.code);
		return -EINVAL;
	}
	
	
	if(state->input == RAA279974_PORT_AFE) {
		if(sdformat->pad == RAA279974_PORT_AFE) {
			state->m_format[sdformat->pad] = sdformat->format;
		}
		/* if pad was AFE sink, migrate to CSI2 source pad */
		state->m_format[RAA279974_PORT_CSI2] = sdformat->format;
		if(state->curr_norm & V4L2_STD_525_60) {
			state->m_fi[RAA279974_PORT_CSI2].interval.numerator = 1;
			state->m_fi[RAA279974_PORT_CSI2].interval.denominator = 60;
		}
		else {
			state->m_fi[RAA279974_PORT_CSI2].interval.numerator = 1;
			state->m_fi[RAA279974_PORT_CSI2].interval.denominator = 50;
		}

		ret = raa279974_mipi_update_afe(state);
		return ret;
	}

	/* AHL */

	if(sdformat->format.field != V4L2_FIELD_NONE 
	&& sdformat->format.field != V4L2_FIELD_ANY) {
		char temp[16];
		field_to_str(sdformat->format.field,temp);
		bk_pr_err("%s invalid field %s\n",__func__, temp);
		return -EINVAL;
	}

#ifdef SKIP_MULTI_FORMAT
	if(sdformat->pad != RAA279974_CSI2_SOURCE) {
		pr_err("%s EINVAL\n",__func__);
		return -EINVAL;
	}
#endif

	req_width = sdformat->format.width;
	req_height = sdformat->format.height;
	req_PseudoFrame = 0;
	/* TDB: Only for 720P PseudoFrame */
	/* DO NOT UPDATE sdformat */


	/* check PseudoFrame that has width+4 value */
	if(req_width & 0x00000007) {
		if(req_height == 2880) {
			req_PseudoFrame = 4;
			req_height = 720;
		}
		else if(req_height == 1440) {
			req_PseudoFrame = 2;
			req_height = 720;
		}
		else {
			/* support only 1280x720 PseudoFrame */
			pr_err("%s EINVAL %dx%d\n",__func__,req_width,req_height);
			return -EINVAL;
		}
		req_width = req_width & 0xFFFFFFF8;
	}
	if(req_PseudoFrame && (sdformat->pad != RAA279974_CSI2_SOURCE)) {
		pr_err("%s EINVAL req PseudoFrame on pad%d\n",__func__, sdformat->pad);
		return -EINVAL;
	}


	chn = sdformat->pad;
	p_format = &state->m_format[chn];
	p_interval = &state->m_fi[chn].interval;

	if(state->PseudoFrame == req_PseudoFrame
	&& p_format->width == req_width
	&& p_format->height == req_height
	) {
		print_fmt_input_mbus(state, __func__, sdformat->pad);
		bk_pr_debug("%s skip same format %dx%dP %s on %d/%d\n",
			__func__,
			p_format->width, p_format->height,
			req_PseudoFrame ? "PF" : " ",
			p_interval->numerator, p_interval->denominator);

		//BK240313 It is same, but we need to update code!
		if(state->m_format[chn].code != sdformat->format.code) {
			bk_pr_debug("%s update code from 0x%04x to 0x%04x\n",
				__func__,
				state->m_format[chn].code, sdformat->format.code);
			state->m_format[chn].code = sdformat->format.code;
		}
		return 0;
	}
	
	/** BKFYI
	 * @code
	 * so, 720P30_37M, 720P60, 720P59.94 and 720P30_74 will be considered as a same format.
	 * only 720P30_XX to 1080P30 or
	 *      1080P30 to 720P30_?? will be supported.
	 *
	 * if you want to move from 720Pxx to 1080P,
	 *  set 720P30 and then execute 1920x1080.
	 * if you want to move from 1080P30 to 720Pxxx,
	 *  set 720P30, and then move to 720Pxx	 
	 * @endcode
	 */

	if(req_height == 1080) {
		/* for 1920x1080. we support only 30fps */
		if(p_interval->denominator != 3000) {
			bk_pr_err("%s invalid %dx%d on %d/%d\n", __func__,
				sdformat->format.width,sdformat->format.height,
				p_interval->numerator,
				p_interval->denominator);
			return -EINVAL;	
		}
		vid_format = AHL_VIDEO_ID_1920X1080P30;
	}
	else {
		/* 
		 * from 1080P30 to for 720Pxx. 
		 * Actually, only 720P30 is available!!!!.
		 */
		/* for 1280x720P 59.94, 60, and 30 fps */
		/* BKFYI We can not support 720P30_74MHz with this method.
		 * use '--set-dv-bt-timings' if you want 720P30_74MHz.
		 */
		
		if(p_interval->denominator == 5994)
			vid_format = AHL_VIDEO_ID_1280X720P59_94;
		else if(p_interval->denominator == 6000)
			vid_format = AHL_VIDEO_ID_1280X720P60;
		else {
			/* denominator == 3000
				vid_format = AHL_VIDEO_ID_1280X720P30_37M; or
				vid_format = AHL_VIDEO_ID_1280X720P30_74M;
				
				If it was AHL_VIDEO_ID_1280X720P30_74M, I will give-up.
			*/
			if(state->vid_format[chn] == AHL_VIDEO_ID_1280X720P30_74M) {
				bk_pr_debug("%s skip same format 720P30_74M to 720P30_37M\n", __func__);
				return 0;
			}
			vid_format = AHL_VIDEO_ID_1280X720P30_37M;
		}
	}
	state->PseudoFrame = req_PseudoFrame;

	state->vid_format[chn] = vid_format;
	ret = set_timings_fi_format(state, chn);
	state->m_format[chn].code = sdformat->format.code;
#ifdef SKIP_MULTI_FORMAT
	if(chn == RAA279974_CSI2_SOURCE) {
		int i;
		for(i=0; i < 4; i++) {
			state->vid_format[i] = vid_format;
			set_timings_fi_format(state, i);
			state->m_format[i].code = sdformat->format.code;
		}
	}
#endif
	print_fmt_input_mbus(state, __func__, sdformat->pad);
	ret = raa279974_mipi_update_ahl(state, chn, __func__);
	return ret;
}

/**
 * raa279974_ops_dv_timings_cap
 *
 * @see dv_timings_cap get the dv timings capabilities 
 * @code
 * VIDIOC_DV_TIMINGS_CAP
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings-cap 4
 *
 *	  DV timings capabilities:
 *		  Minimum Width: 720
 *		  Maximum Width: 1920
 *		  Minimum Height: 480
 *		  Maximum Height: 1080
 *		  Minimum PClock: 13500000
 *		  Maximum PClock: 74250000
 *		  Standards: CTA-861, DMT
 *		  Capabilities: Progressive
 *
 *  v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings-cap 5
 *	  DV timings capabilities:
 *		  Minimum Width: 720
 *		  Maximum Width: 720
 *		  Minimum Height: 480
 *		  Maximum Height: 576
 *		  Minimum PClock: 13500000
 *		  Maximum PClock: 13500000
 *		  Standards: CTA-861, DMT
 *		  Capabilities: Interlaced
 * @endcode
 */
STATIC int raa279974_ops_dv_timings_cap(struct v4l2_subdev *sd,
					   struct v4l2_dv_timings_cap *cap)
{
	int pad = cap->pad;

	*cap = raa279974_ahl_timings_cap;
	cap->pad = pad;

	if(pad == RAA279974_PORT_AFE) {
		cap->bt.min_width = 720;
		cap->bt.min_height = 480;
		cap->bt.max_width = 720;
		cap->bt.max_height = 576;
		cap->bt.min_pixelclock = 13500000;
		cap->bt.max_pixelclock = 13500000;
		cap->bt.capabilities = V4L2_DV_BT_CAP_INTERLACED;
	}
	return 0;
}

/**
 * list supp. standard dv timings
 *
 * @see enum_dv_timings
 * @code
 * format: --list-dv-timings [<pad>]
 * VIDIOC_ENUM_DV_TIMINGS
 * command: 
 *	 v4l2-ctl -d /dev/v4l-subdev1 --list-dv-timings 4
 *
 *	  0   1280x720P   37125000Hz 30.00fps
 *	  1   1280x720P   74250000Hz 60.00fps
 *	  2   1920x1080P  74250000Hz 30.00fps
 *	  3   1280x720P   74176000Hz 59.94fps
 *	  4   1280x720P   74250000Hz 30.00fps
 *	  5   720x480I	13500000Hz 59.94fps for NTSC
 *	  6   720x576I	13500000Hz 50.00fps for PAL
 *	  7   1280x720P   18562500Hz 15.00fps TBD
 *	  8   640x480P	25175000Hz 59.94fps for Invalid
 * @endcode
 */
STATIC int raa279974_ops_enum_dv_timings(struct v4l2_subdev *sd,
					struct v4l2_enum_dv_timings *enum_timings)
{
	int index = enum_timings->index;
	int pad = enum_timings->pad;

	if(index >= AHL_VIDEO_ID_MAX)
		return -EINVAL;

	if(pad == RAA279974_PORT_AFE) {
		index += AHL_VIDEO_ID_720X480I60;
		if(index >= AHL_VIDEO_ID_1280X720P15_18M)
			return -EINVAL;
	}

	enum_timings->timings = raa279974_ahl_video_standards[index].timings;
	return 0;
}

/**
 * raa279974_ops_get_mbus_config
 *
 * for rcsi2_get_active_lanes() on Yocto 5.1.0
 *
 *
 * @param sd
 * @param pad
 * @param cfg
 *
 * @see raa279974_ops_g_mbus_config()
 */
STATIC int raa279974_ops_get_mbus_config(struct v4l2_subdev *sd,
					unsigned int pad,
					struct v4l2_mbus_config *cfg)
{
	struct raa279974_state *state = raa279974_sd_to_state(sd);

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
	//---if(state->vc == 0) 
	//---	cfg->flags |= V4L2_MBUS_CSI2_CHANNELS;

	/* exclusive */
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


static const struct v4l2_subdev_pad_ops raa279974_pad_ops = {
	.enum_mbus_code	  = raa279974_ops_enum_mbus_code,
	.enum_frame_size	 = raa279974_ops_enum_frame_size,
	.enum_frame_interval = raa279974_ops_enum_frame_interval,
	.get_fmt			 = raa279974_ops_get_format,
	.set_fmt			 = raa279974_ops_set_format,
	.dv_timings_cap	  = raa279974_ops_dv_timings_cap,
	.enum_dv_timings	 = raa279974_ops_enum_dv_timings,
	/* for rcsi2_get_active_lanes() on Yocto 5.1.0 */
	/* v4l2_subdev_video_ops provides g_mbus_config, s_mbus_config */
	.get_mbus_config	 = raa279974_ops_get_mbus_config,

//---unused-----------------------------------------
//  int (*init_cfg)(struct v4l2_subdev *sd, struct v4l2_subdev_pad_config *cfg);
//	- initialize the pad config to default values
//	- BKTODO: Is it have a chance to re-init CCH ? Currently, I am using query-dv-timings with state->input
//  int (*get_selection)(struct v4l2_subdev *sd, struct v4l2_subdev_pad_config *cfg, 
//		struct v4l2_subdev_selection *sel);
//	- callback for VIDIOC_SUBDEV_G_SELECTION() ioctl handler code.
//  int (*set_selection)(struct v4l2_subdev *sd, struct v4l2_subdev_pad_config *cfg, 
//		struct v4l2_subdev_selection *sel);
//	- callback for VIDIOC_SUBDEV_S_SELECTION() ioctl handler code.
//	- for cropping.
//  int (*get_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//  int (*set_edid)(struct v4l2_subdev *sd, struct v4l2_edid *edid);
//#ifdef CONFIG_MEDIA_CONTROLLER
//  int (*link_validate)(struct v4l2_subdev *sd, struct media_link *link,struct v4l2_subdev_format *source_fmt, struct v4l2_subdev_format *sink_fmt);
//#endif /* CONFIG_MEDIA_CONTROLLER */
//  int (*get_frame_desc)(struct v4l2_subdev *sd, unsigned int pad, struct v4l2_mbus_frame_desc *fd);
//  int (*set_frame_desc)(struct v4l2_subdev *sd, unsigned int pad, struct v4l2_mbus_frame_desc *fd);
//--------------------------------------------
};



/*
 * -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 * -----------------------------------------------------------------------------
 */
static const struct v4l2_subdev_ops raa279974_ops = {
	.core = &raa279974_core_ops,
	.video = &raa279974_video_ops,
	.pad = &raa279974_pad_ops,
//---unused-----------------------------------------
//	.tuner
//	.audio
};

/*
 * ------------------------------------------------------
 * Media Operations
 * ------------------------------------------------------
 */
static const struct media_entity_operations raa279974_media_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

/*
 * ------------------------------------------------------
 * Device Tree
 * ------------------------------------------------------
 */
/**
 * raa279974_parse_dt
 *
 * @param state
 * @see r8a779m1-ulcb-9974.dts
 * @code
 &i2c4 {
    //--- /delete-node/hdmi-in@34;
    //--- /delete-node/composite-in@70;
    //--- /delete-node/video-receiver@70;

    status = "okay";

    raa279974@3D {
        compatible = "raa,raa279974";
        reg = <0x3D>;
        #address-cells = <1>;
        #size-cells = <0>;
        ahl,debug = <1>;    // 1 for the AHL debug message, and TestPattern
        panel = <0>;        // 0:disable, 720 or 1080 

        port@0 {
            reg = <0>;
            raa279972_ahd0: endpoint@0 {
                virtual-channel = <0>;
                //cch-disable;
                vid.source = <0>;   // 0:ISP 1:HDMI 2:AHD Camera
                vid.media = <1>;    // 0:DVP 1:BT656 2:MIPI_RX
                vid.format = <0>;   // 0:720P30 1:720P60 2:1080P30 3:720P59
            };
        };
        port@1 {
            reg = <1>;
            raa279972_ahd1: endpoint@1 {
                virtual-channel = <1>;
                //cch-disable;
                vid.source = <0>;   // 0:ISP 1:HDMI 2:AHD Camera
                vid.media = <1>;    // 0:DVP 1:BT656 2:MIPI_RX
                vid.format = <0>;   // 0:720P30 1:720P60 2:1080P30 3:720P59
            };
        };
        port@2 {
            reg = <2>;
            raa279972_ahd2: endpoint@2 {
                virtual-channel = <2>;
                //cch-disable;
                vid.source = <0>;   // 0:ISP 1:HDMI 2:AHD Camera
                vid.media = <1>;    // 0:DVP 1:BT656 2:MIPI_RX
                vid.format = <0>;   // 0:720P30 1:720P60 2:1080P30 3:720P59
            };
        };
        port@3 {
            reg = <3>;
            raa279972_ahd3: endpoint@3 {
                virtual-channel = <3>;
                //cch-disable;
                vid.source = <0>;   // 0:ISP 1:HDMI 2:AHD Camera
                vid.media = <1>;    // 0:DVP 1:BT656 2:MIPI_RX
                vid.format = <0>;   // 0:720P30 1:720P60 2:1080P30 3:720P59
            };
        };
        port@4 {
            reg = <4>;
            raa279974_csi2: endpoint {
                clock-lanes = <0>;
                data-lanes = <1 2 3 4>;
                csi-rate =  <594>;  // 720P30_4CH_4Lane = 37.125*16*4/4 
                remote-endpoint = <&csi41_in>;
            };
        };
        // port@5 reserved for CVBS.
        // port@6 reserved for BT601(BT656) output.
    };
};
 * @endcode
 */ 
STATIC int raa279974_parse_dt(struct raa279974_state *state)
{
	struct i2c_client *client = state->client;
	struct device_node *np = client->dev.of_node;
	struct device_node *ep_np = NULL;
	struct of_endpoint ep;
	struct v4l2_fwnode_endpoint v4l2_ep;
	bool found = false;
	int temp;

	bk_pr_debug("%s Name:%s\n",__func__, np->full_name);
	state->sd_fwnode = of_fwnode_handle(np);

	if(of_property_read_u32(np, "ahl,debug", &state->debug) ==0)
		bk_pr_debug("ahl,debug=<%d>\n", state->debug);
	if(of_property_read_u32(np, "panel", &state->panel) ==0)
		bk_pr_debug("panel=<%d>\n", state->panel);

	for_each_endpoint_of_node(state->dev->of_node, ep_np) {
		of_graph_parse_endpoint(ep_np, &ep);

		//--- v4l_info(client, "%s on port %d", of_node_full_name(ep.local_node), ep.port);
		
		bk_pr_debug("ep.port:%d name:%s\n",
			ep.port, ep_np->parent->full_name);

		if (ep.port >= RAA279974_PORT_MAX ) {
			v4l_err(client, "Invalid endpoint %s on port %d",
				of_node_full_name(ep.local_node),
				ep.port);
			continue;
		}

		if (state->endpoints[ep.port]) {
			v4l_err(client, "Multiple port endpoints are not supported");
			continue;
		}
		
		of_node_get(ep_np);
		state->endpoints[ep.port] = ep_np;

		if (ep.port <= RAA279974_PORT3_AHL) {
			if (of_property_read_u32(ep_np, "vid.source", &state->vid_source[ep.port])==0)
				bk_pr_debug("  vid.source[%d]=%d\n",ep.port, state->vid_source[ep.port]);
			if (of_property_read_u32(ep_np, "vid.media", &state->vid_media[ep.port])==0)
				bk_pr_debug("  vid.media[%d]=%d\n", ep.port, state->vid_media[ep.port]);
			if (of_property_read_u32(ep_np, "vid.format", &state->vid_format[ep.port])==0)
				bk_pr_debug("  vid.format[%d]=%d\n",ep.port, state->vid_format[ep.port]);

			if (of_property_read_u32(ep_np, "virtual-channel", &temp)==0) {
				bk_pr_debug("  ch%d virtual-channel=%d\n", ep.port, temp);
				/* save vc for each channel */
				state->vc_swap &= ~(0x03 << (2*ep.port));
				state->vc_swap |=  (temp << (2*ep.port));
			}
			
			if(of_property_read_bool(ep_np, "cch-disable") == true) {
				bk_pr_debug("  ch%d cch-disable\n", ep.port);
				state->cch[ep.port] = CCH_DISABLED;
			}
		}
		if (ep.port == RAA279974_PORT_CSI2) {
			v4l2_ep.bus_type = V4L2_MBUS_CSI2_DPHY;
			v4l2_fwnode_endpoint_parse(of_fwnode_handle(ep_np), &v4l2_ep);

			state->lanes = v4l2_ep.bus.mipi_csi2.num_data_lanes;
			bk_pr_debug("  state->lanes:%d\n", state->lanes);
			bk_pr_debug("  state->vc_swap:0x%04x\n", state->vc_swap);

			found = true;
		}
#ifdef SUPPORT_IMX8QXP
		/* if ep.port == 6,7,8, just ignore.. */
#endif
	}

	return found ? 0 : -ENODEV;
}

/**
 * raa279974_dt_cleanup
 *
 */
STATIC void raa279974_dt_cleanup(struct raa279974_state *state)
{
	unsigned int i;

	for (i = 0; i < RAA279974_PORT_MAX; i++)
		of_node_put(state->endpoints[i]);
}

/*
 * ------------------------------------------------------------------
 * ------------------------------------------------------------------
 */
 
/**
 * raa279974_probe
 *
 * Read 9972 CHIP ID. If failed, enable the dummy mode.  \n
 * Read DTB file.                                        \n
 * Init 9974 chip registers                              \n
 * Init client chip registers that includes 9971 with CCH(ControlChannel) \n
 * Init V4L2 subdev                                      \n
 * Generate "raa279974 4-003d AHL" sd.name               \n
 * Init entity pad                                       \n
 * Init controls                                         \n
 * Registe async subdev.                                 \n
 * Set pixelrate                                         \n
 * wait AHL signal                                       \n
 * check and set testpattern on no video.                \n
 *
 * @param client
 * @param id
 * @return
 *   0:success others:failed
 */ 
STATIC int raa279974_probe(struct i2c_client *client,
			const struct i2c_device_id *id)
{
	struct raa279974_state *state;
	int chn;
	int ret;

	bk_pr_debug("\n");
	printk(KERN_ERR "In raa279974_probe\n");
	bk_pr_debug(" client name [%s] addr:0x%x adapter->name[%s]\n", 
		client->name, client->addr, client->adapter->name);

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		pr_info("**Renesas raa279974_probe failed**");
		return -EIO;
	}

	state = kzalloc(sizeof(struct raa279974_state), GFP_KERNEL);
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
	state->vc = 0x0F; /* for V4L2_MBUS_CSI2_CHANNEL_0,_1,_2,_3 */
	state->lanes = 4; /* for V4L2_MBUS_CSI2_1_LANE + _2_ + _3_ +_4_. Read from DT "data-lanes" */
	state->vc_swap = 0xE4; /* ch3:11 ch2:10 ch1:01 ch0:00. Read from DT "virtial-channel" */

	v4l_info(client, "chip find @ %02x(8bit:%02x) (%s)\n",
		client->addr, client->addr << 1, client->adapter->name);

	state->is_dummy = 0;
	ret = raa279974_check_chip_id(state);
	if (ret) {
		dev_err(&client->dev, "raa279974 check chip id failed\n");
		goto err_free_mutex;
	}

	/* read device tree */
	ret = raa279974_parse_dt(state);
	if (ret) {
		dev_err(&client->dev, "raa279974 parse error\n");
		goto err_free_mutex;
	}
	/* select vid_format[RAA279974_PORT_CSI2], others are readed from DTS */
	state->vid_format[RAA279974_PORT_CSI2] = state->vid_format[0];
	if(is_multi_format(state)) {
		/* If multi-format, select video that has high pixelrate.
		   AHL_VIDEO_ID_1280X720P60 or AHL_VIDEO_ID_1920X1080P30 */
		state->vid_format[RAA279974_PORT_CSI2] = AHL_VIDEO_ID_1280X720P60;
	}

	bk_pr_info("raa279974 ch0[%d:%d:%d] ch1[%d:%d:%d] ch2[%d:%d:%d] ch3[%d:%d:%d] fmt:%d %dCH+%dLANE\n",
		state->vid_source[0], state->vid_media[0], state->vid_format[0],
		state->vid_source[1], state->vid_media[1], state->vid_format[1],
		state->vid_source[2], state->vid_media[2], state->vid_format[2],
		state->vid_source[3], state->vid_media[3], state->vid_format[3],
		state->vid_format[RAA279974_PORT_CSI2],
		get_max_channels(state),
		state->lanes);

	ret = raa289974_check_vid_combination(state);
	if(ret)
		goto err_cleanup_dt;
	ret = raa279974_check_vc_swap_combination(state);
	if(ret)
		goto err_cleanup_dt;

	state->streaming = false;
	state->input = RAA279974_PORT_CSI2;
	state->aspect_ratio.numerator = 16;
	state->aspect_ratio.denominator = 9;

	for(chn=0; chn <= 4; chn++) {
		set_timings_fi_format(state, chn);
		state->m_format[chn].code = MEDIA_BUS_FMT_UYVY8_2X8;
		state->m_format[chn].field = V4L2_FIELD_NONE;
		state->m_format[chn].colorspace = V4L2_COLORSPACE_SMPTE170M;
	}
	state->curr_norm = V4L2_STD_NTSC;
	state->afe_field = 1;
	state->m_format[RAA279974_PORT_AFE].width = 720;
	state->m_format[RAA279974_PORT_AFE].height = 420;
	state->m_format[RAA279974_PORT_AFE].code = MEDIA_BUS_FMT_UYVY8_2X8;
	state->m_format[RAA279974_PORT_AFE].field = V4L2_FIELD_INTERLACED_TB;
	state->m_format[RAA279974_PORT_AFE].colorspace =V4L2_COLORSPACE_SMPTE170M;

	ret=raa279974_init_chip_registers(state); 
	if (ret) {
		bk_pr_err("Fail init_chip_registers()\n");
		goto err_cleanup_dt;
	}
	ret = raa279974_init_clients(state);
	if (ret) {
		bk_pr_err("Fail initialise_clients()\n");
#if 0 /* BKFYI. Skip, to give a chance to re-init on command */
		goto err_cleanup_dt;
#endif
	}

	v4l2_subdev_init(&state->sd, &raa279974_ops);
	state->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	state->sd.owner = state->dev->driver->owner;
	state->sd.dev = state->dev;
	v4l2_set_subdevdata(&state->sd, state);
	snprintf(state->sd.name, sizeof(state->sd.name), "%s %d-%04x %s",
		state->dev->driver->name,
		i2c_adapter_id(state->client->adapter),
		state->client->addr, "AHL"/*identity*/);
	/* for AHL:MEDIA_ENT_F_IO_DTV 
	   for AFE(CVBS):MEDIA_ENT_F_ATV_DECODER
	   for CSI2:MEDIA_ENT_F_UNKNOWN 
	   Other candidate is MEDIA_ENT_F_CAM_SENSOR
	*/
	state->sd.entity.function = MEDIA_ENT_F_IO_DTV;

	state->sd.entity.ops = &raa279974_media_ops;
	state->sd.internal_ops = &raa279974_csi2_internal_ops;
	bk_pr_debug("state->sd.name:%s\n",state->sd.name);

	state->sd.fwnode = of_fwnode_handle(state->endpoints[RAA279974_PORT_CSI2]);
	state->pads[0].flags = MEDIA_PAD_FL_SINK;
	state->pads[1].flags = MEDIA_PAD_FL_SINK;
	state->pads[2].flags = MEDIA_PAD_FL_SINK;
	state->pads[3].flags = MEDIA_PAD_FL_SINK;
	state->pads[4].flags = MEDIA_PAD_FL_SOURCE; /* | MEDIA_PAD_FL_MUST_CONNECT */
	state->pads[5].flags = MEDIA_PAD_FL_SINK; /* for CVBS(AFE) */
#ifdef SUPPORT_IMX8QXP
	state->pads[6].flags = MEDIA_PAD_FL_SOURCE;
	state->pads[7].flags = MEDIA_PAD_FL_SOURCE;
	state->pads[8].flags = MEDIA_PAD_FL_SOURCE;
#endif
	ret = media_entity_pads_init(&state->sd.entity, 
			RAA279974_CSI2_NR_PADS,
			state->pads);
	if (ret) {
		pr_err("Fail media_entity_pads_init()\n");
		goto err_cleanup_clients; 
	}

	ret = raa279974_init_controls(state);
	if (ret) {
		pr_err("Fail init_controls()\n");
		goto err_cleanup_media;
	}
	ret = v4l2_async_register_subdev(&state->sd);
	if (ret) {
		pr_err("Fail v4l2_async_register_subdev()\n");
		goto err_free_ctrl;
	}

	raa279974_set_pixelrate(&state->sd, state->m_timings[RAA279974_PORT_CSI2].bt.pixelclock);

	/* wait ahl signal, and execute calibraion */
	for(chn=0; chn < 4; chn++) {
		ret = raa279974_ahl_wait_signal(state, chn, 150);
		if(ret==0)
			raa279974_ahl_ch_calib(state, chn);
	}
	/* add csi_reset after download tables */
	raa279974_mipitx_csi_reset(state,0);
	raa279974_mipitx_csi_reset(state,1);

	raa279974_print_all_current_video_size(state);
	raa279974_check_and_set_testpattern(state);

	pr_info("Finish raa279974_probe\n");

	return 0;

err_free_ctrl:
	v4l2_ctrl_handler_free(&state->ctrl_hdl);
err_cleanup_media:
	media_entity_cleanup(&state->sd.entity);
err_cleanup_clients:
	raa279974_unregister_clients(state);
err_cleanup_dt:
	raa279974_dt_cleanup(state);
err_free_mutex:
	mutex_destroy(&state->mutex);
	kfree(state);

	return ret;
}

static int raa279974_remove(struct i2c_client *client)
{
	struct raa279974_state *state = i2c_get_clientdata(client);

	v4l2_async_unregister_subdev(&state->sd);
	v4l2_ctrl_handler_free(&state->ctrl_hdl);
	media_entity_cleanup(&state->sd.entity);
	raa279974_unregister_clients(state);
	raa279974_dt_cleanup(state);
	mutex_destroy(&state->mutex);
	kfree(state);
	return 0;
}

#ifdef CONFIG_PM_SLEEP
static int raa279974_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct raa279974_state *state = i2c_get_clientdata(client);

	if(state->is_dummy)
		return 0;

	raa279974_mipitx_power(state, 0);

	return 0;
}

static int raa279974_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct raa279974_state *state = i2c_get_clientdata(client);

	if(state->is_dummy)
		return 0;

	raa279974_mipitx_power(state, 1);

	return 0;
}

static const struct dev_pm_ops raa279974_pm_ops = {
	SET_LATE_SYSTEM_SLEEP_PM_OPS(raa279974_suspend, raa279974_resume)
};
#endif

static const struct i2c_device_id raa279974_id[] = {
	{ "raa279974", 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, raa279974_id);

static const struct of_device_id raa279974_of_table[] = {
	{ .compatible = "raa,raa279974", },
	{ }
};
MODULE_DEVICE_TABLE(of, raa279974_of_table);

static struct i2c_driver raa279974_driver = {
	.driver = {
		.name = "raa279974",
#ifdef CONFIG_PM_SLEEP
		.pm = &raa279974_pm_ops,
#endif
		.of_match_table = raa279974_of_table,
	},
	.probe = raa279974_probe,
	.remove = raa279974_remove,
	.id_table = raa279974_id,
};

module_i2c_driver(raa279974_driver);

MODULE_AUTHOR("Brian Kang <brian.kang.ry@renesas.com>");
MODULE_DESCRIPTION("RAA279974 AHL video decoder");
MODULE_LICENSE("GPL v2");


