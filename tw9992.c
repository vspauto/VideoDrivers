/*
 * Driver for Renesas TW9992 AFE receiver
 *
 * Copyright (C) 2018-2023 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 *
 * Authors:
 *  Brian Kang <brian.kang.ry@renesas.com>
 *
 * Reference: tw9992
 *
 * Change History
 * ==============
 * 180315 0.0 BrianKang First Release 
 * 180316 0.1 BrianKang Add PAL. Add dummy. Add TestPattern.
 * 180320 0.2 BrianKang Add s_routing on AFE.
 *
 * 190311 0.3 BKang merge tw9992-core.c tw9992-afe,c tw9992-csi2.c and tw9992.h
 *				Base Yocto-Gen3 3.9.0.
 *
 * 220922 0.4 Base Yocto-Gen3 5.9.0
 *				Add v4l2_ep.bus_type = V4L2_MBUS_CSI2_DPHY; on v4l2_fwnode_endpoint_parse().
 *				Add tw9992_reset() on tw9992_mipi_power(ON).
 *
 * 231006 0.5 Add TEST_FS_MISSING
 *            Add framemode with V4L2_FIELD_NONE
 *            use ./9992/ntsc.sh
 *            use ./9992/framemode.sh
 *            use ./9992/seqtb.sh
 * 231011     Remove TEST_FS_MISSING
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
#include <media/v4l2-ioctl.h>
#include <media/v4l2-fwnode.h>

/*
 * To test FS missing on the beginning with FrameMode.
 * Do not use on the normal case
 */
// #define TEST_FS_MISSING


#if 0 //BootMessage
-----------
Case 1: Dummy
[    2.543732] In tw9992_probe
[    2.546535] tw9992 4-003d: chip find @ 0x7a (e66d8000.i2c)
[    2.552203] tw9992 4-003d: ReadTW88:read reg error: reg= 0
[    2.557706]  ***enable dummy to debug***
[    2.561707] tw9992 4-003d: ReadTW88:read reg error: reg= 1
[    2.567196] tw9992 id:FFFFFFFF rev:FFFFFFFF is found.
[    2.610535] state->sd.name:tw9992 4-003d afe
[    2.621084] Finish tw9992_probe

Case 1: Normal
[    2.458255] i2c-rcar e66d8000.i2c: probed
[    2.463619] In tw9992_probe
[    2.466419] tw9992 4-003d: chip find @ 0x7a (e66d8000.i2c)
[    2.472325] tw9992 id:92 rev: 0 is found.
[    2.520186] state->sd.name:tw9992 4-003d afe
[    2.526505] Finish tw9992_probe
[    2.533583] rcar-csi2 feaa0000.csi2: 1 lanes found
[    2.542853] rcar-vin e6ef0000.video: Device registered as video0
[    2.548934] rcar-vin e6ef1000.video: Device registered as video1
[    2.555033] rcar-vin e6ef2000.video: Device registered as video2
[    2.561115] rcar-vin e6ef3000.video: Device registered as video3
[    2.567197] rcar-vin e6ef4000.video: Device registered as video4
[    2.573274] rcar-vin e6ef5000.video: Device registered as video5
[    2.579355] rcar-vin e6ef6000.video: Device registered as video6
[    2.585433] rcar-vin e6ef7000.video: Device registered as video7
#endif

#if 0 //media-ctl command for NTSC
systemctl stop weston@root.service
media-ctl -r
media-ctl -l "'rcar_csi2 feaa0000.csi2':1->'VIN0 output':0 [1]"
media-ctl -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
media-ctl --get-v4l2 "'rcar_csi2 feaa0000.csi2':1"
#endif

#if 0 //Topology
     +----+               +----+               +----+
(0)->|    | MIPITX        |    |->(1) ==> (0)->|VIN0|
(1)->|    |->(4) ==> (0)->|    |               +----+
(2)->|9992|               |csi2|->(2) ~~~ VIN1
(3)->|    |               |    |->(3) ~~~ VIN2
     |    |               |    |->(4) ~~~ VIN3
     +----+               +----+

media-ctl -p
------------
- entity 1: rcar_csi2 feaa0000.csi2 (5 pads, 9 links)
            type V4L2 subdev subtype Unknown flags 0
            device node name /dev/v4l-subdev0
        pad0: Sink
                [fmt:UYVY8_1X16/720x480 field:interlaced]
                <- "tw9992 4-003d afe":4 [ENABLED,IMMUTABLE]
        pad1: Source
                [fmt:UYVY8_1X16/720x480 field:interlaced]
                -> "VIN0 output":0 [ENABLED]
                -> "VIN1 output":0 []
                -> "VIN2 output":0 []
        pad2: Source
                [fmt:UYVY8_1X16/720x480 field:interlaced]
                -> "VIN0 output":0 []
                -> "VIN1 output":0 []
                -> "VIN3 output":0 []
        pad3: Source
                [fmt:UYVY8_1X16/720x480 field:interlaced]
                -> "VIN2 output":0 []
        pad4: Source
                [fmt:UYVY8_1X16/720x480 field:interlaced]
                -> "VIN3 output":0 []

- entity 7: tw9992 4-003d afe (5 pads, 1 link)
            type V4L2 subdev subtype Decoder flags 0
            device node name /dev/v4l-subdev1
        pad0: Sink
        pad1: Sink
        pad2: Sink
        pad3: Sink
        pad4: Source
                [fmt:UYVY8_1X16/720x480 field:interlaced colorspace:rec709]
                -> "rcar_csi2 feaa0000.csi2":0 [ENABLED,IMMUTABLE]

- entity 19: VIN0 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video0
        pad0: Sink
                <- "rcar_csi2 feaa0000.csi2":1 [ENABLED]
                <- "rcar_csi2 feaa0000.csi2":2 []
...
#endif

#if 0 //execution command
./rcar-vin2drm -s 720x480 --field interlaced
#endif


#if 0 //Command

set routing
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '2 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '3 -> 4 [1]'
get routing
	v4l2-ctl -d  /dev/v4l-subdev1 --g-routing
		example:	ex: 0 -> 2 [1]

gstreamer command example(broken on Yocto 5.9.0)
gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! \
video/x-raw, format=UYVY, interlace-mode=interleaved ! \
queue ! vspfilter ! video/x-raw, format=BGRA ! waylandsink

gst-launch-1.0 v4l2src ! video/x-raw, interlace-mode=interleaved ! waylandsink

command for NTSC on CVBS1
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 4 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
	media-ctl -d /dev/media0 -V "'tw9992 4-003d afe':4 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl -d /dev/media0 -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	./iii

command for NTSC on CVBS2
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 4 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
	media-ctl -d /dev/media0 -V "'tw9992 4-003d afe':4 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl -d /dev/media0 -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	./iii

command for PAL on CVBS4
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '3 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '3 -> 4 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
	media-ctl -d /dev/media0 -V "'tw9992 4-003d afe':4 [fmt:UYVY8_1X16/720x576 field:interlaced]"
	media-ctl -d /dev/media0 -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x576 field:interlaced]"
	./iii

command for ctrl (VIDIOC_S_CTRL)
	TO see blue screen
		v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=1
		and then execute NTSC command.
	TO see black screen
		v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=2
		and then execute NTSC command.
	TO go back to normal screen
		v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=0
		and then execute NTSC command.

Other commands
	v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc 
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
	v4l2-ctl -d /dev/v4l-subdev1 --get-standard
	v4l2-ctl -d /dev/v4l-subdev1 -l
#endif


#if 0 //HW Salvator-XS
Connect MIPI
-------------
	TW9992	  Salvator-XS
	CN5  <==> CN29

Connect Power
-------------
Note: pin starts from 1.

	TW9992	  Salvator-XS
	J2_1 <--> CN32_PIN2(or PIN5) : GND
	J2_3 <--> CN32_PIN6(or PIN7) : 3.3V
Or
	J2_1 <--> CN3_PIN8 : GND
	J2_3 <--> CN3_PIN9 : 3.3V
Or
	J2_1 <--> CN4_PIN8 : GND
	J2_3 <--> CN4_PIN9 : 3.3V

I2C ID(8Bit)
------
Addr	GP0	GP1
88h		0	0
8Ah		1	0
78h		0	1
7Ah		1	1 (default)

#endif

#if 0 //On H3ESK+CeX
NTSC
	# ----------------
	# 9992 NTSC script
	# ----------------

	echo Disable wayland/weston
	systemctl stop weston@root.service

	echo Select 1 mipi lane
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 1'

	echo setup media-ctl topology
	media-ctl -r
	media-ctl -l "'rcar_csi2 feaa0000.csi2':1->'VIN0 output':0 [1]"
	media-ctl -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl -V "'tw9992 2-003d afe':4 [fmt:UYVY8_1X16/720x480 field:interlaced]"

	echo execute rcar-vin2drm.
	echo type q to quit. 
	echo
	./rcar-vin2drm -s 720x480 --field interlaced


FRAMEMODE
	# ----------------
	# 9992 FrameMode script
	# ----------------

	echo Disable wayland/weston
	systemctl stop weston@root.service

	echo Select 1 mipi lane
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 1'

	echo setup media-ctl topology
	media-ctl -r
	media-ctl -l "'rcar_csi2 feaa0000.csi2':1->'VIN0 output':0 [1]"
	media-ctl -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:none]"
	media-ctl -V "'tw9992 2-003d afe':4 [fmt:UYVY8_1X16/720x480 field:none]"

	echo execute rcar-vin2drm.
	echo type q to quit. 
	echo
	./rcar-vin2drm -s 720x480

SEQ_TB
	# ----------------
	# 9992 SEQ TB script
	# ----------------

	echo Disable wayland/weston
	systemctl stop weston@root.service

	echo Select 1 mipi lane
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 1'

	echo setup media-ctl topology
	media-ctl -r
	media-ctl -l "'rcar_csi2 feaa0000.csi2':1->'VIN0 output':0 [1]"
	media-ctl -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:seq-tb]"
	media-ctl -V "'tw9992 2-003d afe':4 [fmt:UYVY8_1X16/720x480 field:seq-tb]"

	echo execute rcar-vin2drm.
	echo type q to quit. 
	echo
	./rcar-vin2drm -s 720x480 --field seq-tb 

	#---------------------
	# Note: It has a green bar in the middle bacese PAGE_SIZE. 
	#	See rvin_fill_hw_slot() on rcar-dma.c
	#       It using "vin->format.sizeimage / 2" for bottom field location.
	#---------------------
#endif


/* search include/linux/version.h 
		  include/generated/uapi/linux/version.h
#define LINUX_VERSION_CODE 265728
#define KERNEL_VERSION(a,b,c) (((a) << 16) + ((b) << 8) + (c))
 265728 = 0x40E00 4.14.0
*/

#define	bk_pr_err(fmt,args...) pr_err(fmt,##args)
#define	bk_pr_debug(fmt,args...) pr_debug(fmt,##args)
#define	bk_pr_warning(fmt,args...) pr_debug(fmt,##args)


//-------------------------------------------------------------------
/* I2C slave addresses */
#define TW9992_I2C_IO   0x3D
#define TW9992_CHIP_ID  0x92

enum tw9992_ports {
	TW9992_PORT_AIN0 = 0,
	TW9992_PORT_AIN1 = 1,
	TW9992_PORT_AIN2 = 2,
	TW9992_PORT_AIN3 = 3,
	TW9992_PORT_TX   = 4,
	TW9992_PORT_MAX  = 5,
};
#define TW9992_AFE_SOURCE  TW9992_PORT_TX
#define TW9992_AFE_NR_PADS TW9992_PORT_MAX

struct tw9992_state {
	struct device *dev;
	struct i2c_client *client;
	struct v4l2_subdev sd;
	struct v4l2_ctrl_handler ctrl_hdl;
	struct mutex mutex;

	struct device_node *endpoints[TW9992_PORT_MAX];
	struct media_pad pads[TW9992_AFE_NR_PADS];

	struct v4l2_mbus_framefmt format;
	struct v4l2_fract aspect_ratio;
	struct v4l2_subdev_frame_interval fi;

	bool streaming;
	v4l2_std_id curr_norm;
	int afe_field;
	unsigned int input;
	unsigned int vc_ch;

	int is_dummy;
	int power;
};
#define tw9992_ctrl_to_state(ctrl) \
	container_of(ctrl->handler, struct tw9992_state, ctrl_hdl)
#define tw9992_sd_to_state(a) container_of(a, struct tw9992_state, sd)
#define tw9992_clinet_to_state(a) container_of(a, struct tw9992_state, client)


#define TW9992_AFE_STATUS_REG	0x03
	#define TW9992_AFE_STATUS_VDLOSS	0x80	/*Video Loss */
	#define TW9992_AFE_STATUS_HLOCK		0x40	/*HLOCK*/
	#define TW9992_AFE_STATUS_FIELD		0x10	/*EVEN Field*/
	#define TW9992_AFE_STATUS_DET50		0x01	/*50Hz source*/
	#define TW9992_AFE_STATUS_LOCK		0x68	/*[6]HLOCK [5]SLOCK 3[VLOCK]*/
	#define TW9992_AFE_STATUS_NOSIGNAL_MASK (TW9992_AFE_STATUS_VDLOSS | TW9992_AFE_STATUS_LOCK)

#define TW9992_AFE_STD_REG	0x1C
	#define TW9992_AFE_STD_NTSC			0x00
	#define TW9992_AFE_STD_PAL			0x10
	#define TW9992_AFE_STD_SECAM		0x20
	#define TW9992_AFE_STD_NTSC4		0x30
	#define TW9992_AFE_STD_PAL_M		0x40 
	#define TW9992_AFE_STD_PAL_CN		0x50 
	#define TW9992_AFE_STD_PAL_60		0x60 
	#define TW9992_AFE_STD_INVALID		0x70
	#define TW9992_AFE_STD_MASK			0x70
	#define TW9992_AFE_STD_SET_AUTO		7
#define TW9992_AFE_MVSN_REG	0x30

#define TW9992_AFE_FMODE1_REG	0x71
	#define TW9992_AFE_FMODE1_ONE_FE		0x20
#define TW9992_AFE_FMODE3_REG	0x73
	#define TW9992_AFE_FMODE3_FS_SPECIAL	0x20

//-------------------------------------------------------------------
// I2C
//-------------------------------------------------------------------

struct reg_value {
	u8 reg;
	u8 value;
};

static int WriteTW88(struct i2c_client *i2c_client, u8 reg, u8 val)
{
	s32 ret;

	ret = i2c_smbus_write_byte_data(i2c_client, reg, val);
	if (ret < 0) {
		dev_info(&i2c_client->dev,
			"%s:write reg error:reg=%2x,val=%2x\n", __func__,
			reg, val);
		return -1;
	}
	return 0;
}

static int WriteTW88S(struct i2c_client *i2c_client, struct reg_value *config, int size)
{
	int i;
	for(i=0; i < size; i++)
		WriteTW88(i2c_client, config[i].reg, config[i].value);
	return 0;
}

#ifdef TEST_FS_MISSING
static int WriteTW88S_skip(struct i2c_client *i2c_client, struct reg_value *config, int size)
{
	int i;
	for(i=0; i < size; i++) {
		if(config[i].reg == 0x70
		|| config[i].reg == 0x71
		|| config[i].reg == 0x73)
			continue;

		WriteTW88(i2c_client, config[i].reg, config[i].value);
	}
	return 0;
}
#endif

static int ReadTW88(struct i2c_client *i2c_client, u8 reg)
{
	int val;

	val = i2c_smbus_read_byte_data(i2c_client, reg);
	if (val < 0) {
		dev_info(&i2c_client->dev,
			"%s:read reg error: reg=%2x\n", __func__, reg);
		return -1;
	}
	return val;
}

#define ReadTW88WordInc(client, RESULT, REG1) \
    RESULT = ReadTW88(client, REG1); \
    RESULT <<= 8; \
    RESULT |= ReadTW88(client, REG1+1)

/*  TW9992 major register description.
    R02[3:0] YSEL. 0=YIN0.
    R06[7]  1:SoftReset, auto clear.
    R0C[4]  1:7.5 IRE Black Level.
    R70[7]  1:MIPI PowerDown.
    R70[4]  1:MIPI_PAL_25_Frame.
    R71[5]  1:Frame Mode.
    R73[5]  1:FS_SPECIAL=1.
    R73[4:0]R74[7:0] Active Area Height. NTSC=240, PAL=288.
    R7F[1:0] VC 
*/
static struct reg_value tw9992_regs_default[] = {
	{0x02,0x40},{0x04,0x00},{0x05,0x09},{0x06,0x00},
	{0x07,0x02},
	{0x08,0x12},{0x09,0xF0},{0x0A,0x09},{0x0B,0xD1},
	{0x0C,0xCC},{0x0D,0x00},
	{0x10,0x00},{0x11,0x64},{0x12,0x11},{0x13,0x80},
	{0x14,0x80},{0x15,0x00},{0x17,0x80},
	{0x18,0x44},{0x19,0x06},{0x1A,0x00},
	{0x1C,0x0F},{0x1D,0x7F},{0x1F,0x00},
	{0x20,0x50},{0x21,0x22},{0x22,0xF0},{0x23,0xD8},
	{0x24,0xBC},{0x25,0xB8},{0x26,0x44},{0x27,0x38},
	{0x28,0x00},{0x29,0x00},{0x2A,0x78},{0x2B,0x44},
	{0x2C,0x30},{0x2D,0x14},{0x2E,0xA5},{0x2F,0xE0},
	{0x33,0x05},{0x34,0x1A},{0x35,0x00},{0x36,0x5A},
	{0x37,0x18},
	{0x38,0xDD},{0x39,0x00},{0x3A,0x30},{0x3B,0x00},
	{0x3C,0x00},{0x3D,0x00},{0x3F,0x1A},
	{0x40,0x80},{0x41,0x00},{0x42,0x00},
	{0x48,0x02},{0x49,0x00},{0x4A,0x81},{0x4B,0x0A},
	{0x4C,0x00},{0x4D,0x01},{0x4E,0x01},
	{0x50,0x00},{0x51,0x00},{0x52,0x00},
	{0x56,0x00},{0x57,0x00},
	{0x58,0x00},
	{0x60,0x00},{0x61,0x00},{0x62,0x00},
	{0x70,0x81},{0x71,0x85},{0x72,0xA0},{0x73,0x20},
	{0x74,0xF0},{0x75,0x00},{0x76,0x17},{0x77,0x05},
	{0x78,0x88},{0x79,0x06},{0x7A,0x28},{0x7B,0x46},
	{0x7C,0xB3},{0x7D,0x06},{0x7E,0x13},{0x7F,0x10},
	{0x80,0x05},{0x81,0xA0},{0x82,0x13},{0x83,0x11},
	{0x84,0x02},{0x85,0x0E},{0x86,0x08},{0x87,0x37},
	{0x88,0x00},{0x89,0x00},{0x8A,0x02},{0x8B,0x33},
	{0x8C,0x22},{0x8D,0x03},{0x8E,0x22},{0x8F,0x01},
	{0x90,0x00},{0x91,0x0C},{0x92,0x00},{0x93,0x0E},
	{0x94,0x07},{0x95,0xFF},{0x96,0x1A},
	{0x9B,0x02},
	{0xA0,0x00},{0xA1,0x00},{0xA2,0x30},{0xA3,0xC0},
	{0xA4,0x00},
	{0xC0,0x06},{0xC1,0x20},{0xC2,0x30},{0xC3,0x00},
	{0xC8,0x58},{0xCA,0x1E},{0xCB,0x1A},
	{0xD1,0x0E},{0xD2,0x0C},
	{0xCF,0x0E}, 
	{0xD3,0x0A},{0xD4,0x0E},{0xD0,0x0E}
};
/* BKFYI: 231011. add 0x71 for FrameMode recovery */
static struct reg_value tw9992_regs_mipi_ntsc[] = {
	{0x07,0x02},{0x08,0x14},{0x09,0xf0},{0x0a,0x13},
	{0x0b,0xd0},{0x70,0x81},{0x71,0x85},{0x73,0x20},{0x74,0x0F}
};
static struct reg_value tw9992_regs_mipi_pal[] = {
	{0x07,0x12},{0x08,0x18},{0x09,0x20},{0x0a,0x0E},
	{0x0b,0xd0},{0x70,0x91},{0x71,0x85},{0x73,0x21},{0x74,0x20}
};


#ifdef TEST_FS_MISSING
/*
 * to test, divide it as two steps.
 *
 * 1st:
 *	if(state->format.field == V4L2_FIELD_NONE 
 *	|| state->format.field == V4L2_FIELD_SEQ_TB) {
 *		test_fs_mission_on_set_format(state);
 *		return 0;
 *	}
 *
 * 2nd:
 *	if(on && (state->format.field == V4L2_FIELD_NONE || state->format.field == V4L2_FIELD_SEQ_TB)) {
 *		test_fs_mission_on_mipi_power_on(state);
 *		return 0;
 *	}
 *
 */

static int test_fs_mission_on_set_format(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 reg;

	reg = ReadTW88(client, 0x70);
	if((reg & 0x80) == 0)
		bk_pr_err("@@@%s wrong. R070[7] was 0!@@@\n", __func__);

	/* just follow-up Firmware */
	reg = ReadTW88(client, 0x06);
	WriteTW88(client, 0x06, reg | 0x80);

	WriteTW88(client, 0x70, 0x81);

	reg = ReadTW88(client, 0x71);
	WriteTW88(client, 0x71, reg | 0x20);
	reg = ReadTW88(client, 0x73);
	WriteTW88(client, 0x73, reg | 0x20);

	WriteTW88(client, 0x02, 0x40);
	WriteTW88(client, 0x36, 0x7A);	//DD was 0x5A
	WriteTW88(client, 0x1D, 0x03);	//DD was 0x7F
	WriteTW88(client, 0x0A, 0x17);	//DD was 0x09
	WriteTW88(client, 0x12, 0x33);	//DD was 0x11
	WriteTW88(client, 0x13, 0x90);	//DD was 0x80
	WriteTW88(client, 0x14, 0x90);	//DD was 0x80
	WriteTW88(client, 0x17, 0x82);	//DD was 0x80
	WriteTW88(client, 0x1C, 0x0F);
	WriteTW88(client, 0x2E, 0xAB);	//DD was 0xA5
	WriteTW88(client, 0x48, 0x02);
	WriteTW88(client, 0x4A, 0x81);
	WriteTW88(client, 0x4B, 0x0A);
	WriteTW88(client, 0xA2, 0x30);

	return 0;
}

static int test_fs_mission_on_mipi_power_on(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;
	int i;

	i = 0;
	while(i < 100) {
		tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
		if((tmp & TW9992_AFE_STATUS_VDLOSS) ==0) {
			tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
			if((tmp & 0x68) == 0x68)
				break;
		}
		i++;
		usleep_range(9000,11000); /* 10ms */
	}
	if(i >= 100) { //BKFYI we wait 10*100ms = 1sec.
		bk_pr_err("\n@@@Video Lock Failed!!!@@@\n");
		goto FAIL_FIELD_WAIT;
	}

	/* wait field 0 */
	i = 0;
	while(1) {
		tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
		if((tmp & 0x10) == 0)
			break;
		i++;
		usleep_range(900,1100); /* 1ms */
	}
	//if(i) /* BKFYI: I assume it will be 0~17ms */
		bk_pr_err("wait field0 %dms\n", i);

	/* wait field 1 */
	i = 0;
	while(1) {
		tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
		if(tmp & 0x10)
			break;
		i++;
		usleep_range(900,1100); /* 1ms */
	}
	//if(i) /* BKFYI: I assume it will be 16~17. when it has 3ms, [system time] reports correct 16mS  */
		bk_pr_err("wait field1 %dms\n", i);

	/* BKFYI: we are on field1!
		When we trun on MIPI Power, MIPI signal will be outputed from field0.
	*/
FAIL_FIELD_WAIT:
	WriteTW88(client, 0x70, 0x01); /* [7]=0 */
	tmp = ReadTW88(client, 0x73);
	WriteTW88(client, 0x73, tmp & ~0x20);

	/* BKNote I did not executes tw9992_reset() that was used for FieldOrder issue */

	return 0;
}

#if 0
static int tw9992_wait_stable_std(struct tw9992_state *state);
/*
	0: soft reset			R06[7]=1
	1: stop mipi output		R70[7]=1
	2: frame mode			R71[5]=1
	3: FS option			R73[5]=1
	4: download reg			except R70 and R73, (maybe 0x71)
	5: check video & lock state
	6: power-on mipi		R70[7]=0
       wait 20ms
	7: Normal FS			R73[5]=0
*/
int tw9992_test_fs_missing(struct tw9992_state *state, v4l2_std_id std)
{
	struct i2c_client *client = state->client;
	u8 reg;
	int count;
	int ret;

	if(state->is_dummy)
		return 0;

	reg = ReadTW88(client, 0x06);
	WriteTW88(client, 0x06, reg | 0x80);

	reg = ReadTW88(client, 0x70);
	WriteTW88(client, 0x70, reg | 0x80);

	reg = ReadTW88(client, 0x71);
	WriteTW88(client, 0x71, reg | 0x20);
	reg = ReadTW88(client, 0x73);
	WriteTW88(client, 0x73, reg | 0x20);

	//BKNote:
	//	Errta request download all registers except R70 and R73.
	//  Errta did not probit R71 update. Can I remove the FrameMode ?
	//
	//	It using R70 and R73
	//	R70[7] always "1". We can use the tables
	//		default	0x81
	//		ntsc	0x81
	//		pal		0x91
	//	R73[5] always "1". We can use the tables
	//		default 0x20
	//		ntsc	0x20
	//		pal		0x21
	//
	//	R71[5]
	//		default using 0x85. 
	//		FrameMode will be removed!.
	WriteTW88S_skip(client, tw9992_regs_default, ARRAY_SIZE(tw9992_regs_default));
	if(std & V4L2_STD_525_60) {
		bk_pr_debug("%s NTSC\n",__func__);
		WriteTW88S_skip(client, tw9992_regs_mipi_ntsc, ARRAY_SIZE(tw9992_regs_mipi_ntsc));
	}
	else {
		bk_pr_debug("%s PAL\n",__func__);
		WriteTW88S_skip(client, tw9992_regs_mipi_pal, ARRAY_SIZE(tw9992_regs_mipi_pal));
	}

	count=0;
CHECK_VIDEO:
	count++;
	ret = tw9992_wait_stable_std(state);
	if(ret == 100) {
		//ERRTA requests keep check. But, I do not want to make a hang-up.
		bk_pr_err("%s Fail![%d]\n", __func__, count);
		if(count==100) {
			bk_pr_err("%s Giveup\n", __func__);
			return 1;
		}
		goto CHECK_VIDEO;
	}
	reg = ReadTW88(client, 0x70);
	WriteTW88(client, 0x70, reg & ~0x80);
	
	usleep_range(19000,21000); /* wait 20ms */

	reg = ReadTW88(client, 0x73);
	WriteTW88(client, 0x73, reg & ~0x20);

	//----------------------------------
	// Errta flowchart request to goback to "CHECK_VIDEO"
	// Instead of the "goto CHECK_VIDEO", I just add one more check routine..
	ret = tw9992_wait_stable_std(state);
	if(ret == 100) {
		bk_pr_err("%s Fail! something wrong!\n", __func__);
	}

	//------------------------------
	//BKNote: this routine remove R73[5] !. I don't know the side effect!.
	//-------------------------------

	return 0;
}
#endif

#endif //..TEST_FS_MISSING


static int tw9992_reset(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	WriteTW88(client,0x06, ReadTW88(client,0x06) | 0x80);
	return 0; 
}

static int tw9992_mipi_framemode(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	WriteTW88(client, 0x71, ReadTW88(client, 0x71) | 0x20);
	WriteTW88(client, 0x73, ReadTW88(client, 0x73) & ~0x20);
	return 0;
}

static int tw9992_mipi_power(struct tw9992_state *state, bool on)
{
	struct i2c_client *client = state->client;
	u8 reg;

	if(state->is_dummy)
		return 0;

#ifdef TEST_FS_MISSING
	if(on && (state->format.field == V4L2_FIELD_NONE || state->format.field == V4L2_FIELD_SEQ_TB)) {
		test_fs_mission_on_mipi_power_on(state);
		/* BKNote I did not executes tw9992_reset() that was used for FieldOrder issue */
		return 0;
	}
#endif
	reg = ReadTW88(client, 0x70);
	if(on) reg &= ~0x80;
	else   reg |=  0x80;
	WriteTW88(client, 0x70, reg);

	/* Add for FieldOrder issue */
	if(on)
		tw9992_reset(state);

	return 0;
}

static int tw9992_csi2_set_virtual_channel(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;
	u8 tmp;

	if(state->is_dummy)
		return 0;

	tmp = ReadTW88(client, 0x7F) & 0xFC;
	WriteTW88(client, 0x7F, tmp | state->vc_ch);

	return 0;
}


//---AFE -------------------------------------------------
#define TW9992_AFE_STD_NTSC     0x00
#define TW9992_AFE_STD_PAL      0x10
#define TW9992_AFE_STD_SECAM    0x20
#define TW9992_AFE_STD_NTSC4    0x30
#define TW9992_AFE_STD_PAL_M    0x40 
#define TW9992_AFE_STD_PAL_CN   0x50 
#define TW9992_AFE_STD_PAL_60   0x60 
#define TW9992_AFE_STD_INVALID  0x70 
#define TW9992_AFE_STD_SET_AUTO 7
static int tw9992_afe_status(struct tw9992_state *state, u32 *signal, v4l2_std_id *std)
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

	tmp = ReadTW88(client, 0x03);
	if(signal) {
		*signal = 0;
		if((tmp & 0xE8) != 0x68) *signal = V4L2_IN_ST_NO_SIGNAL;
		if(*signal)
			bk_pr_debug("tw9992_afe_status NO_SIGNAL\n");
	}
	if (!std)
		return 0;

	tmp = ReadTW88(client, 0x1C);
	tmp &= 0x70;
	if(tmp == 0x10 
	|| tmp == 0x20 
	|| tmp == 0x50) {
		bk_pr_debug("tw9992_afe_status PAL\n");
		*std = V4L2_STD_PAL;
	}
	else if(tmp == 0x70) {
		bk_pr_debug("tw9992_afe_status InvalidSTD\n");
		*std = V4L2_STD_UNKNOWN;
	} else {
		bk_pr_debug("tw9992_afe_status NTSC\n");
		*std = V4L2_STD_NTSC;
	}

	return 0;
}


#if 0 //BKNote: No one use.
static void wait_field(struct tw9992_state *state, int f)
{
	struct i2c_client *client = state->client;
	volatile u8 tmp;

	if(f) {
		while(1) {
			tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
			if(tmp & TW9992_AFE_STATUS_VDLOSS)
				return;
			if((tmp & TW9992_AFE_STATUS_FIELD) ==0)
				break;
		}
		while(1) {
			tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
			if(tmp & TW9992_AFE_STATUS_VDLOSS)
				return;
			if(tmp & TW9992_AFE_STATUS_FIELD)
				break;
		}
	}
	else {
		while(1) {
			tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
			if(tmp & TW9992_AFE_STATUS_VDLOSS)
				return;
			if(tmp & TW9992_AFE_STATUS_FIELD)
				break;
		}
		while(1) {
			tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
			if(tmp & TW9992_AFE_STATUS_VDLOSS)
				return;
			if((tmp & TW9992_AFE_STATUS_FIELD) ==0)
				break;
		}
	}
}
#endif

static int tw9992_wait_stable_std(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;
	volatile u8 rSTD,rSTATUS,rMVSN;
	int i;
	int count;
	
	count=0;
	for(i=0; i < 100; i++) {
		rSTD = ReadTW88(client, TW9992_AFE_STD_REG);
		if((rSTD & 0x80) == 0) {
			rSTATUS = ReadTW88(client, TW9992_AFE_STATUS_REG);
			rMVSN = ReadTW88(client, TW9992_AFE_MVSN_REG);
			if((rSTATUS & 0x40)
			&& (rMVSN & 0xE0)==0) {
				if(i==0) {
					state->afe_field=0;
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
	state->afe_field=0;
	return i;
}


static int tw9992_mipi_update_afe(struct tw9992_state *state, v4l2_std_id std)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	tw9992_mipi_power(state, 0);
	if(std & V4L2_STD_525_60) {
		bk_pr_debug("%s NTSC\n",__func__);
		WriteTW88S(client, tw9992_regs_mipi_ntsc, ARRAY_SIZE(tw9992_regs_mipi_ntsc));
	}
	else {
		bk_pr_debug("%s PAL\n",__func__);
		WriteTW88S(client, tw9992_regs_mipi_pal, ARRAY_SIZE(tw9992_regs_mipi_pal));
	}

	/* If you assign the progressive on CVBS, I will enable the framemode */
	if(state->format.field == V4L2_FIELD_NONE) {
		bk_pr_debug("%s FrameMode\n",__func__);
		tw9992_mipi_framemode(state);
	}

	if(state->power)
		tw9992_mipi_power(state, 1);

	return 0;
}

static int tw9992_afe_std(v4l2_std_id std) 
{
	if (std == V4L2_STD_PAL_60)
		return TW9992_AFE_STD_PAL_60;
	if (std == V4L2_STD_NTSC_443)
		return TW9992_AFE_STD_NTSC4;
	if (std == V4L2_STD_PAL_N)
		return TW9992_AFE_STD_PAL;
	if (std == V4L2_STD_PAL_M)
		return TW9992_AFE_STD_PAL_M;
	if (std == V4L2_STD_PAL_Nc)
		return TW9992_AFE_STD_PAL_CN;
	if (std & V4L2_STD_NTSC)
		return TW9992_AFE_STD_NTSC;
	if (std & V4L2_STD_PAL)
		return TW9992_AFE_STD_PAL;
	if (std & V4L2_STD_SECAM)
		return TW9992_AFE_STD_SECAM;

	return -EINVAL;
}

static int tw9992_afe_s_input(struct tw9992_state *state, unsigned int input)
{
	struct i2c_client *client = state->client;
	u8 tmp;
	u8 ysel;

	if(state->is_dummy)
		return 0;

#ifdef TW9992_DIFFERENTIAL_INPUT
	/* 8,9,a,b */
	ysel = input+8;
#else
	/* 0,2,4,6 */
	ysel = input*2;
#endif

	tmp = ReadTW88(client, 0x02) & 0xF0;
	tmp |= (ysel & 0x0F);
	WriteTW88(client, 0x02, tmp);
	return 0;
}

static int tw9992_afe_g_pixelaspect(struct v4l2_subdev *sd,
				struct v4l2_fract *aspect)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);

	if (state->curr_norm & V4L2_STD_525_60) {
		aspect->numerator = 11;
		aspect->denominator = 10;
	} else {
		aspect->numerator = 54;
		aspect->denominator = 59;
	}
	return 0;
}

static int tw9992_check_chip_id(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;
	int id, rev;

	if(state->is_dummy) {
		pr_info("tw9992 dummy driver\n");
		return 0;
	}

	id = ReadTW88(client, 0x00);
	if (id != TW9992_CHIP_ID) {
		bk_pr_warning("tw9992 is not found, chip id reg 0x00 = 0x%x.\n", id);
		pr_err(" ***enable dummy to debug***\n");
		state->is_dummy=1; /* or return -ENODEV;*/
	}
	rev = ReadTW88(client, 0x01);
	pr_info("tw9992 id:%2X rev:%2X is found.\n",id, rev);
	return 0;
}

static int tw9992_init_chip_registers(struct tw9992_state *state)
{
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	bk_pr_debug("download tw9992 default regs.");

	tw9992_mipi_power(state, 0);

	WriteTW88S(client, tw9992_regs_default, ARRAY_SIZE(tw9992_regs_default));
	tw9992_csi2_set_virtual_channel(state);
	if(state->input)
		tw9992_afe_s_input(state, state->input);
	WriteTW88S(client, tw9992_regs_mipi_ntsc, ARRAY_SIZE(tw9992_regs_mipi_ntsc));
	if(state->power)
		tw9992_mipi_power(state, 1);
	tw9992_reset(state);

	return 0;
}


/* -----------------------------------------------------------------------------
 * v4l2_subdev_internal_ops
 */

static int tw9992_csi2_registered(struct v4l2_subdev *sd)
{
	bk_pr_debug("%s Registered %s (%s)", __func__, "AFE", sd->name);
	return 0;
}


static const struct v4l2_subdev_internal_ops tw9992_csi2_internal_ops = {
	.registered = tw9992_csi2_registered,
};

/*------------------------------------------------------
 * Subdev module and controls
 */

int tw9992_set_pixelrate(struct v4l2_subdev *sd, s64 rate)
{
	struct v4l2_ctrl *ctrl;

	ctrl = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_PIXEL_RATE);
	if (!ctrl)
		return -EINVAL;

	return v4l2_ctrl_s_ctrl_int64(ctrl, rate);
}

static const char * const afe_ctrl_frp_menu[] = {
	"Disabled",
	"Solid Blue",
	"Solid Black"
};

/* Contrast Control */
#define TW9992_IA_CONTRAST_Y    0x11    /* Contrast REG111 */
#define TW9992_IA_CON_MIN	    0       /* Minimum contrast */
#define TW9992_IA_CON_DEF	    128     /* Default */
#define TW9992_IA_CON_MAX	    255     /* Maximum contrast */

/* Saturation Control */
#define TW9992_IA_CONTRAST_CB   0x13    /* Saturation Cb REG113 */
#define TW9992_IA_CONTRAST_CR   0x14    /* Saturation Cr REG114 */
#define TW9992_IA_SAT_MIN       0       /* Minimum saturation */
#define TW9992_IA_SAT_DEF       128     /* Default */
#define TW9992_IA_SAT_MAX       255     /* Maximum saturation */

/* Brightness Control */
#define TW9992_IA_BRIGHTNESS_Y  0x10    /* Brightness REG110 */
#define TW9992_IA_BRI_MIN       -128    /* Luma is -512d */
#define TW9992_IA_BRI_DEF       0       /* Luma is 0 */
#define TW9992_IA_BRI_MAX       127     /* Luma is 508d */

/* Hue Control */
#define TW9992_IA_HUE           0x15    /* Hue REG115 */
#define TW9992_IA_HUE_MIN	    0       /* -90 degree */
#define TW9992_IA_HUE_DEF	    32      /*   0 degree */
#define TW9992_IA_HUE_MAX	    63      /* +90 degree */

/* Sharpness */
#define TW9992_IA_SHARPNESS     0x12  /* Sharpness REG112 */
#define TW9992_IA_SHARP_MIN     0
#define TW9992_IA_SHARP_DEF     1
#define TW9992_IA_SHARP_MAX     15

static int tw9992_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tw9992_state *state = tw9992_ctrl_to_state(ctrl);
	struct i2c_client *client = state->client;
	u8 tmp;

	if(ctrl->id == V4L2_CID_PIXEL_RATE)
		return 0;

	if(state->is_dummy)
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_BRIGHTNESS:
		WriteTW88(client, (u8)TW9992_IA_BRIGHTNESS_Y,ctrl->val);
		break;
	case V4L2_CID_CONTRAST:
		WriteTW88(client, (u8)TW9992_IA_CONTRAST_Y,ctrl->val);
		break;
	case V4L2_CID_SATURATION:
		WriteTW88(client, (u8)TW9992_IA_CONTRAST_CB,ctrl->val);
		WriteTW88(client, (u8)TW9992_IA_CONTRAST_CR,ctrl->val);
		break;
	case V4L2_CID_HUE:
		tmp = ctrl->val;
		/*convert SW to HW*/
		if(tmp==32)       tmp = 32;  //32    =>32
		else if(tmp < 32) tmp += 33; //0..31 =>33..63
		else              tmp -= 33; //33..63=>0..31 
		WriteTW88(client, (u8)TW9992_IA_HUE, tmp);
		break;
	case V4L2_CID_BLACK_LEVEL:
		tmp = ReadTW88(client, 0x0C);
		if(ctrl->val) tmp |= 0x10;
		else            tmp &= ~0x10;
		WriteTW88(client, 0x0C, tmp);
		break;
	case V4L2_CID_AUTO_WHITE_BALANCE:
		tmp = ReadTW88(client, 0x80);
		if(ctrl->val) tmp |= 0x81;
		else    tmp &= ~0x81;
		WriteTW88(client, 0x80, tmp);
		break;
	case V4L2_CID_SHARPNESS:
		tmp = ReadTW88(client, 0x12);
		tmp &= 0xF0;
		tmp |= ctrl->val;
		WriteTW88(client, 0x12,tmp);
		break;
	case V4L2_CID_TEST_PATTERN:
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

static const struct v4l2_ctrl_ops tw9992_ctrl_ops = {
	.s_ctrl = tw9992_s_ctrl,
};

static int tw9992_init_controls(struct tw9992_state *state)
{
	int ret;

	v4l2_ctrl_handler_init(&state->ctrl_hdl, 6);

	state->ctrl_hdl.lock = &state->mutex;

	v4l2_ctrl_new_std(&state->ctrl_hdl, &tw9992_ctrl_ops,
			  V4L2_CID_PIXEL_RATE, 1, INT_MAX, 1, 1);

	v4l2_ctrl_new_std(&state->ctrl_hdl, &tw9992_ctrl_ops,
		V4L2_CID_BRIGHTNESS, 
		TW9992_IA_BRI_MIN, TW9992_IA_BRI_MAX, 
		1, TW9992_IA_BRI_DEF);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &tw9992_ctrl_ops,
		V4L2_CID_CONTRAST, 
		TW9992_IA_CON_MIN, TW9992_IA_CON_MAX, 
		1, TW9992_IA_CON_DEF);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &tw9992_ctrl_ops,
		V4L2_CID_SATURATION, 
		TW9992_IA_SAT_MIN, TW9992_IA_SAT_MAX, 
		1, TW9992_IA_SAT_DEF);
	v4l2_ctrl_new_std(&state->ctrl_hdl, &tw9992_ctrl_ops,
		V4L2_CID_HUE, 
		TW9992_IA_HUE_MIN, TW9992_IA_HUE_MAX, 
		1, TW9992_IA_HUE_DEF);

	v4l2_ctrl_new_std_menu_items(&state->ctrl_hdl, &tw9992_ctrl_ops,
		V4L2_CID_TEST_PATTERN, ARRAY_SIZE(afe_ctrl_frp_menu) - 1,
		0, 0, afe_ctrl_frp_menu);


	state->sd.ctrl_handler = &state->ctrl_hdl;
	if (state->ctrl_hdl.error) {
		v4l2_ctrl_handler_free(&state->ctrl_hdl);
		pr_err("%s state->ctrl_hdl.error\n",__func__);
		return state->ctrl_hdl.error;
	}

	ret = v4l2_ctrl_handler_setup(&state->ctrl_hdl);
	if(ret) {
		pr_err("%s v4l2_ctrl_handler_setup\n",__func__);
	}
	return ret;
}



/* -----------------------------------------------------------------------------
 * v4l2_subdev_core_ops
 */
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
static int tw9992_core_g_register(struct v4l2_subdev *sd,
		struct v4l2_dbg_register *reg)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(state->is_dummy) {
		reg->val =0xBF;
		return 0;
	}

	if(reg->match.addr != TW9992_I2C_IO)
		return -EINVAL;

	reg->val = (u8)ReadTW88(client, (u8)reg->reg) & 0x00FF;
	return 0;
}

static int tw9992_core_s_register(struct v4l2_subdev *sd, 
		const struct v4l2_dbg_register *reg)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct i2c_client *client = state->client;

	if(state->is_dummy)
		return 0;

	if(reg->match.addr != TW9992_I2C_IO)
		return -EINVAL;

	WriteTW88(client, (u8)reg->reg, (u8)reg->val);
	return 0;
}
#endif

static int tw9992_core_s_power(struct v4l2_subdev *sd, int on)
{
	struct tw9992_state *state = v4l2_get_subdevdata(sd);

	bk_pr_debug("%s on:%d\n",__func__, on);

	if(state->is_dummy)
		return 0;

	state->power = on;
	tw9992_mipi_power(state, on);
	return 0;
}

static const struct v4l2_subdev_core_ops tw9992_core_ops = {
#if defined(CONFIG_VIDEO_ADV_DEBUG) || defined(CONFIG_VIDEO_BKADV_DEBUG)
	.g_register = tw9992_core_g_register,
	.s_register = tw9992_core_s_register,
#endif
	.s_power	= tw9992_core_s_power,
};



/* -----------------------------------------------------------------------------
 * v4l2_subdev_video_ops
 */
static int tw9992_afe_s_routing(struct v4l2_subdev *sd,
		u32 input, u32 output, u32 config)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	int ret = 0;

	bk_pr_debug("%s: input %d\n", __func__, input);

	mutex_lock(&state->mutex);

	if(input > TW9992_PORT_AIN3) {
		pr_err("%s input %d too big\n",__func__,input);
		input = 0;
	}

	if(state->input != input) {
		state->input = input;
		if(state->streaming != false)
			pr_err("%s state->streaming was ON\n",__func__);
		state->streaming = false;
		state->curr_norm = V4L2_STD_NTSC_M;

		ret = tw9992_afe_s_input(state, state->input);
		tw9992_wait_stable_std(state);
	}

	mutex_unlock(&state->mutex);

	return ret;
}

static int tw9992_afe_g_routing(struct v4l2_subdev *sd,
		u32 *input, u32 *output, u32 *config)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);

	if(input==0
	|| output==0
	|| config==0) {
		pr_err("%s: FAIL\n", __func__);
		return -EINVAL;
	}
	*input = state->input;
	*output = TW9992_PORT_TX;
	*config = 1;

	return 0;
}

#if 0 /* for future support. It needs below pad operation. */
static const struct v4l2_subdev_pad_ops tw9992_pad_ops = {
	.get_routing = tw9992_afe_get_routing,
	.set_routing = tw9992_afe_set_routing,
};
static int tw9992_afe_set_routing(struct v4l2_subdev *sd,
				   struct v4l2_subdev_routing *routing)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct v4l2_subdev_route *r = routing->routes;
	int input = -1;
	unsigned int i;
    int ret = 0;

	if (routing->num_routes > TW9992_AFE_ROUTES_MAX)
		return -ENOSPC;

	for (i = 0; i < routing->num_routes; i++) {
		if (r->sink_pad > TW9992_AFE_SINK_AIN3 ||
		    r->sink_stream != 0 ||
		    r->source_pad != TW9992_AFE_SOURCE ||
		    r->source_stream != 0)
			return -EINVAL;

		if (r->flags & V4L2_SUBDEV_ROUTE_FL_ACTIVE) {
			if (input != -1)
				return -EMLINK;

			input = r->sink_pad;
		}
		r++;
	}

	if (input != -1) {
		state->input = input;

        if(state->streaming != false)
            pr_err("%s afe->streaming was ON\n",__func__);
        state->streaming = false;
        state->curr_norm = V4L2_STD_NTSC_M;

        ret = tw9992_afe_s_input(state, state->input);
		return ret;
	}
	return 0;
}
static int tw9992_afe_get_routing(struct v4l2_subdev *sd,
				   struct v4l2_subdev_routing *routing)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct v4l2_subdev_route *r = routing->routes;
	unsigned int i;

	/* There are one possible route from each sink */
	if (routing->num_routes < TW9992_AFE_ROUTES_MAX) {
		routing->num_routes = TW9992_AFE_ROUTES_MAX;
		return -ENOSPC;
	}
	routing->num_routes = TW9992_AFE_ROUTES_MAX;

	for (i = TW9992_AFE_SINK_AIN0; i <= TW9992_AFE_SINK_AIN3; i++) {
		r->sink_pad = i;
		r->sink_stream = 0;
		r->source_pad = TW9992_AFE_SOURCE;
		r->source_stream = 0;
		r->flags = state->input == i ? V4L2_SUBDEV_ROUTE_FL_ACTIVE : 0;
		r++;
	}

	return 0;
}
#endif

static int tw9992_afe_g_std(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct i2c_client *client = state->client;
	u8 tmp;

	*norm = state->curr_norm;

	bk_pr_debug("%s norm:%x %s\n", __func__,
		(unsigned int)state->curr_norm, 
		state->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");
		
	return 0;
}

static int tw9992_afe_s_std(struct v4l2_subdev *sd, v4l2_std_id std)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	int afe_std = tw9992_afe_std(std);

	if (afe_std < 0)
		return afe_std;

	state->curr_norm = std;
	bk_pr_debug("%s norm:%x %s\n", __func__,
		(unsigned int)state->curr_norm, 
		state->curr_norm & V4L2_STD_525_60 ? "60Hz":"50Hz");

	return 0;
}

static int tw9992_afe_querystd(struct v4l2_subdev *sd, v4l2_std_id *std)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	int ret;

	mutex_lock(&state->mutex);

	if (state->streaming) {
		ret = -EBUSY;
		goto unlock;
	}
	ret = tw9992_afe_status(state, NULL, std);
unlock:
	mutex_unlock(&state->mutex);

	return ret;
}

static int tw9992_afe_g_tvnorms(struct v4l2_subdev *sd, v4l2_std_id *norm)
{
	*norm = V4L2_STD_ALL;
	return 0;
}

static int tw9992_afe_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	int ret;

	mutex_lock(&state->mutex);
	ret = tw9992_afe_status(state, status, NULL);
	mutex_unlock(&state->mutex);
	return ret;
}

static int tw9992_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct i2c_client *client = state->client;
	u8 tmp;

	bk_pr_debug("%s enable:%d\n",__func__, enable);

	mutex_lock(&state->mutex);
	state->streaming = enable;
	if(enable) {
		if(state->power == 0)
			pr_err("%s Err state->power was 0\n",__func__);

		//--- wait_field(state, state->afe_field);
		if(state->is_dummy ==0) {
			tmp = ReadTW88(client, TW9992_AFE_STATUS_REG);
			bk_pr_debug("Field:%d:%d\n",state->afe_field, tmp & 0x10 ? 1:0);
		}
	}
	mutex_unlock(&state->mutex);

	return 0;
}


static const struct v4l2_subdev_video_ops tw9992_video_ops = {
	.s_routing = tw9992_afe_s_routing,
	.g_routing = tw9992_afe_g_routing,
	.g_std = tw9992_afe_g_std,
	.s_std = tw9992_afe_s_std,
	.querystd = tw9992_afe_querystd,
	.g_tvnorms = tw9992_afe_g_tvnorms,
	.g_input_status = tw9992_afe_g_input_status,
	.s_stream = tw9992_s_stream,
	.g_pixelaspect = tw9992_afe_g_pixelaspect,
	/*
	 * we are using fixed "1 MIPI lane", 
	 * if you want add code on below,
	 *.g_mbus_config	= your code
	 *.s_mbus_config	= your code 
	 *
	 * and change tw9992_get_mbus_config()
	*/
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 */

static int tw9992_csi2_enum_mbus_code(struct v4l2_subdev *sd,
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

static int tw9992_get_format(struct v4l2_subdev *sd,
					struct v4l2_subdev_pad_config *cfg,
					struct v4l2_subdev_format *sdformat)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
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

	if (sdformat->pad != TW9992_AFE_SOURCE)
		return -EINVAL;

	sdformat->format = state->format;

	return 0;
}

static int tw9992_set_format(struct v4l2_subdev *sd,
					struct v4l2_subdev_pad_config *cfg,
					struct v4l2_subdev_format *sdformat)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct v4l2_mbus_framefmt *mbusformat;
#ifdef TEST_FS_MISSING
	volatile u8 reg;
	struct i2c_client *client;
#endif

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
		*mbusformat = sdformat->format;
		return 0;
	}

	if (sdformat->pad != TW9992_AFE_SOURCE)
		return -EINVAL;

	if(state->curr_norm & V4L2_STD_525_60) {
		if(sdformat->format.width != 720
		|| sdformat->format.height != 480)
		pr_err("%s Warn norm:%x %dx%d\n",__func__,
			(unsigned int)state->curr_norm,
			sdformat->format.width,sdformat->format.height);
	}
	else {
		if(sdformat->format.width != 720
		|| sdformat->format.height != 576)
		pr_err("%s Warn norm:%x %dx%d\n",__func__,
			(unsigned int)state->curr_norm,
			sdformat->format.width,sdformat->format.height);
	}
	if(sdformat->format.code != MEDIA_BUS_FMT_UYVY8_1X16 /* 0x200f */
	&& sdformat->format.code != MEDIA_BUS_FMT_UYVY8_2X8) /* 0x2006 */
		pr_err("%s Warn code:%x\n",__func__,sdformat->format.code);

	if(sdformat->format.field != V4L2_FIELD_INTERLACED
	&& sdformat->format.field != V4L2_FIELD_NONE) /* for FrameMode */
		pr_err("%s Warn field:%x\n",__func__,sdformat->format.field);

	state->format = sdformat->format;
	tw9992_set_pixelrate(sd, 13500000);

#ifdef TEST_FS_MISSING
	if(state->format.field == V4L2_FIELD_NONE 
	|| state->format.field == V4L2_FIELD_SEQ_TB) {
		test_fs_mission_on_set_format(state);
		return 0;
	}
#endif
	
	tw9992_mipi_update_afe(state, state->curr_norm);
	tw9992_wait_stable_std(state);

	return 0;
}

static int tw9992_init_cfg(struct v4l2_subdev *sd,
				struct v4l2_subdev_pad_config *cfg)
{
	struct tw9992_state *state = tw9992_sd_to_state(sd);
	struct v4l2_subdev_format fmt = {
		.which = cfg ? V4L2_SUBDEV_FORMAT_TRY
			: V4L2_SUBDEV_FORMAT_ACTIVE,
		.pad = TW9992_AFE_SOURCE,
	};
	
	bk_pr_debug("%s\n",__func__);

	fmt.format.width = 720;
	if(state->curr_norm & V4L2_STD_525_60)
		fmt.format.height = 480;
	else
		fmt.format.height = 576;
	fmt.format.code = MEDIA_BUS_FMT_UYVY8_2X8; //or MEDIA_BUS_FMT_UYVY8_1X16;
	fmt.format.field = V4L2_FIELD_INTERLACED;

	return tw9992_set_format(sd, cfg, &fmt);
}

/*
 * for rcsi2_get_active_lanes() on Yocto 5.1.0
 */
static int tw9992_get_mbus_config(struct v4l2_subdev *sd,
	unsigned int pad, struct v4l2_mbus_config *cfg)
{
	cfg->type  = V4L2_MBUS_CSI2_DPHY;
	cfg->flags = V4L2_MBUS_CSI2_1_LANE |
                 V4L2_MBUS_CSI2_CHANNEL_0 |
                 V4L2_MBUS_CSI2_NONCONTINUOUS_CLOCK;

	return 0;
}

static const struct v4l2_subdev_pad_ops tw9992_pad_ops = {
	.init_cfg = tw9992_init_cfg,
	.enum_mbus_code = tw9992_csi2_enum_mbus_code,
	.set_fmt = tw9992_set_format,
	.get_fmt = tw9992_get_format,
	.get_mbus_config = tw9992_get_mbus_config,
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */
static const struct v4l2_subdev_ops tw9992_ops = {
	.core = &tw9992_core_ops,
	.video = &tw9992_video_ops,
	.pad = &tw9992_pad_ops,
};


/* -----------------------------------------------------------------------------
 * Media Operations
 */

static const struct media_entity_operations tw9992_media_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static int tw9992_parse_dt(struct tw9992_state *state)
{
	struct device_node *ep_np = NULL;
	struct of_endpoint ep;
	bool found = false;
	struct v4l2_fwnode_endpoint v4l2_ep;
	struct i2c_client *client = state->client;
	int temp;

	bk_pr_debug("On tw9992_parse_dt\n");

	if (of_property_read_u32(state->dev->of_node, "tw9992,is-dummy", &temp) ==0) {
		if(state->is_dummy != temp) {
			if(state->is_dummy)
				bk_pr_debug("%s Note. read is-dummy:%d, but ignore\n", __func__, temp);
			else {
				pr_info("%s ***enable dummy to debug***\n",__func__);
				state->is_dummy = 1;
			}
		}
	}
	if (of_property_read_u32(state->dev->of_node, "tw9992,vc", &temp) ==0) {
		state->vc_ch = temp;
		pr_info("%s vc:%d\n", __func__,temp);
	}

	for_each_endpoint_of_node(state->dev->of_node, ep_np) {
		of_graph_parse_endpoint(ep_np, &ep);

		v4l2_ep.bus_type = V4L2_MBUS_CSI2_DPHY; 		
		v4l2_fwnode_endpoint_parse(of_fwnode_handle(ep_np), &v4l2_ep);

		//v4l_info(client, "Endpoint %s on port %d",
		//		of_node_full_name(ep.local_node),
		//		ep.port);

		if (ep.port >= TW9992_PORT_MAX ) {
			v4l_err(client, "Invalid endpoint %s on port %d",
				of_node_full_name(ep.local_node),
				ep.port);
			continue;
		}

		if (state->endpoints[ep.port]) {
			v4l_err(client,	"Multiple port endpoints are not supported");
			continue;
		}

		of_node_get(ep_np);
		state->endpoints[ep.port] = ep_np;

		found = true;
	}

	return found ? 0 : -ENODEV;
}

static void tw9992_dt_cleanup(struct tw9992_state *state)
{
	unsigned int i;

	for (i = 0; i < TW9992_PORT_MAX; i++)
		of_node_put(state->endpoints[i]);
}


static int tw9992_probe(struct i2c_client *client,
			const struct i2c_device_id *id)
{
	struct tw9992_state *state;
	unsigned int i;
	int ret;

	printk(KERN_ERR "In tw9992_probe\n");

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		pr_info("**Renesas tw9992_probe failed**");
		return -EIO;
	}

	state = kzalloc(sizeof(struct tw9992_state), GFP_KERNEL);
	if (state == NULL) {
		pr_err("%s ENOMEM\n",__func__);
		return -ENOMEM;
	}
	mutex_init(&state->mutex);

	state->dev = &client->dev;
	state->client = client;
	i2c_set_clientdata(client, state);

	v4l_info(client, "chip find @ 0x%02x (%s)\n",
		client->addr << 1, client->adapter->name);

	state->is_dummy = 0;
	ret = tw9992_check_chip_id(state);
	if (ret) {
		dev_err(&client->dev, "tw9992 check chip id failed\n");
		goto err_free_mutex;
	}

	ret = tw9992_parse_dt(state);
	if (ret) {
		dev_err(&client->dev, "tw9992 parse error\n");
		goto err_free_mutex;
	}

	ret=tw9992_init_chip_registers(state); 
	if (ret) {
		bk_pr_err("Fail init_chip_registers()\n");
		goto err_cleanup_dt;
	}

	state->input = 0;
	state->power = 0;
	state->streaming = false;
	state->curr_norm = V4L2_STD_NTSC;
	state->afe_field = 0;
	state->fi.interval.numerator = 1;
	state->fi.interval.denominator = 60; 
	state->format.width = 720;
	state->format.height = 480;
	state->format.code = MEDIA_BUS_FMT_UYVY8_2X8; //or MEDIA_BUS_FMT_UYVY8_1X16;
	state->format.field = V4L2_FIELD_INTERLACED;
	state->format.colorspace = V4L2_COLORSPACE_SMPTE170M;
	//state->format.xfer_func = V4L2_XFER_FUNC_DEFAULT;
	//state->format.ycbcr_enc = V4L2_YCBCR_ENC_601;
	//state->format.quantization = V4L2_QUANTIZATION_LIM_RANGE;
	state->aspect_ratio.numerator = 11;
	state->aspect_ratio.denominator = 10;

	v4l2_subdev_init(&state->sd, &tw9992_ops);
	state->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	state->sd.owner = state->dev->driver->owner;
	state->sd.dev = state->dev;
	v4l2_set_subdevdata(&state->sd, state);

	snprintf(state->sd.name, sizeof(state->sd.name), 
		"%s %d-%04x %s",
		state->dev->driver->name,
		i2c_adapter_id(state->client->adapter),
		state->client->addr, "afe");

	state->sd.entity.function = MEDIA_ENT_F_ATV_DECODER;
	state->sd.entity.ops = &tw9992_media_ops;
	state->sd.internal_ops = &tw9992_csi2_internal_ops;
	pr_info("state->sd.name:%s\n", state->sd.name);

	state->sd.fwnode = of_fwnode_handle(state->endpoints[TW9992_PORT_TX]);

	for (i = TW9992_PORT_AIN0; i <= TW9992_PORT_AIN3; i++)
		state->pads[i].flags = MEDIA_PAD_FL_SINK;
	state->pads[TW9992_PORT_TX].flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&state->sd.entity, TW9992_PORT_MAX,
			state->pads);
	if (ret) {
		pr_err("Fail media_entity_pads_init\n");
		goto err_cleanup_clients; 
	}
	ret = tw9992_init_controls(state);
	if (ret) {
		pr_err("Fail tw9992_init_controls\n");
		goto err_free_media;
	}
	tw9992_set_pixelrate(&state->sd, 13500000);	

	ret = v4l2_async_register_subdev(&state->sd);
	if (ret) {
		pr_err("Fail v4l2_async_register_subdev\n");
		goto err_free_ctrl;
	}
	pr_info("Finish tw9992_probe\n");
	return 0;

err_free_ctrl:
	v4l2_ctrl_handler_free(&state->ctrl_hdl);
err_free_media:
	media_entity_cleanup(&state->sd.entity);
err_cleanup_clients:
err_cleanup_dt:
	tw9992_dt_cleanup(state);
err_free_mutex:
	mutex_destroy(&state->mutex);
	kfree(state);

	return ret;
}

static int tw9992_remove(struct i2c_client *client)
{
	struct tw9992_state *state = i2c_get_clientdata(client);

	v4l2_async_unregister_subdev(&state->sd);
	v4l2_ctrl_handler_free(&state->ctrl_hdl);
	media_entity_cleanup(&state->sd.entity);
	tw9992_dt_cleanup(state);
	mutex_destroy(&state->mutex);
	kfree(state);
	return 0;
}

#ifdef CONFIG_PM_SLEEP
static int tw9992_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct tw9992_state *state = i2c_get_clientdata(client);

	if(state->is_dummy)
		return 0;

	state->power = 0;
	tw9992_mipi_power(state, 0);

	return 0;
}

static int tw9992_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct tw9992_state *state = i2c_get_clientdata(client);

	if(state->is_dummy)
		return 0;

	state->power = 1;
	tw9992_mipi_power(state, 1);
	tw9992_reset(state);

	return 0;
}

static const struct dev_pm_ops tw9992_pm_ops = {
	SET_LATE_SYSTEM_SLEEP_PM_OPS(tw9992_suspend, tw9992_resume)
};
#endif

static const struct i2c_device_id tw9992_id[] = {
	{ "tw9992", 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, tw9992_id);

static const struct of_device_id tw9992_of_table[] = {
	{ .compatible = "tw,tw9992", },
	{ }
};
MODULE_DEVICE_TABLE(of, tw9992_of_table);

static struct i2c_driver tw9992_driver = {
	.driver = {
		.name = "tw9992",
#ifdef CONFIG_PM_SLEEP
		.pm = &tw9992_pm_ops,
#endif
		.of_match_table = tw9992_of_table,
	},
	.probe = tw9992_probe,
	.remove = tw9992_remove,
	.id_table = tw9992_id,
};

module_i2c_driver(tw9992_driver);

MODULE_AUTHOR("Brian Kang <brian.kang.ry@renesas.com>");
MODULE_DESCRIPTION("TW9992 video decoder");
MODULE_LICENSE("GPL v2");

