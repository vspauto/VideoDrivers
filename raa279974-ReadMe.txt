RAA279974 ReadMe

By Brian Kang
Date: 5/31/2023

RAA279974(9974) is an extended version of RAA279972 that supports 4 channels.

9974 receives 4 AHL signal from 4 raa279971, and sends MIPI signal to SoC.
The maximum MIPI lane is "4".

9974 can support "BGR", but device driver supports only V4L2_PIX_FMT_UYVY.
9974 device driver can support CVBS input, but raa279974 EVB does not have CVBS connector.
raa279974 EVB has raa278842 panel controller, but I2C does not connect to SoC.

It based on 
	Yocto BSP 5.9.0
	Kernel 5.10.41
	HW H3ESK. (I hope we have CeX revision)

DTB
	H3SK			r8a77951-ulcb.dtb
					r8a77951-ulcb-9974.dtb
					r8a77950-ulcb-9974.dtb (for WS1.0)
	H3ESK			r8a779m1-ulcb.dtb
					r8a779m1-ulcb-9974.dtb
	H3ESK+CeX		r8a779m1-ulcb-CeX-9974.dtb

HW Errta
	ECC error.
	R694[2:0]R695[7:0] pic_height on 1080P30 8bit BUS.

Source code use TAB:4. Adjust TAB:4 on your editor.

TODO:
	Test 2CH 2Lane.
	Test AFE(CVBS).
	Support Pseudo-Frame
	Support MEDIA_BUS_FMT_RGB888_1X24.
	Support 640x480.


1. I2C

1.1 I2C Speed

Base on H3SK, I2C4 using 400KHz, I2C2 using 100KHz.
I assume "ak4613: codec@10" or "cs2000: clk-multiplier@4f" require 100KHz on I2C2.

	r8a77951.dtsi	define i2cN.
	ulcb.dtsi
		i2c2 clock-frequency = <100000>;
		i2c4 clock-frequency = <400000>;

1.2 I2C retry

On the very beginning, I2C was not stable on Salvator-X, it conflicts with some 
other chip.(I forget the detail reason).
So, Device driver tried once more, and if it failed again, it tried with 
i2c_smbus_write_byte_data() that is 100KHz.
Now, that SKIP_I2C_RETRY_ROUTINE is renamed as DO_I2C_RETRY_ROUTINE, and removed.
This option also effects on CCH.

1.3 Client I2C device

EAA279974 EVB(Evaluation Board) has RAA278842 that can connect 1080P(or 720P) Panel.
The I2C between SoC and RAA278842 is not connected on RAA279974 EVB.
So, SoC can not physically use RAA278842.
To use, 
	connect I2C between SoC and raa278842.
	Assign 1080 or 720 at "panel=<...>" on DTB.
	Add "#define SUPPORT_8842".

1.4 Control Channel (CCH)

raa279974 communicates with raa279971 with CCH.
It using 10 retries.(#define CC_RETRY    10)

1.4.1 CCH Initialation
	step1. set CCH config registers.
	step2. set Remote_ID and ALIAS_ID at R400~R405.
	step3. set GPO mode to init CCH.
	step4. Read ReadOnly register to confirm the connection.
	step5. Download the register value to initialize the remote device.

1.4.2 CCH  Write Command
	use ALIAS_ID.
	max 8 bytes include the index.
	step1. _WriteI2C().
	step2. raa279972_cch_check_WrStatus().
		step2.1 wait if vblank flag was on.
		step2.2 read the write status register.(R430)
		step2.3 check the Write Done flag on IRQ register(R011[0]).
				If fail, clear IRQ flag.
		step2.4 check the write status register.
	step3. If fail, retry step1, step2.

1.4.3 CCH Read Command
	use REMOTE_I2C_ID with channel number.
	max 8 bytes.
	step1. clear IRQ.
	step2. set remote_idx, remote_i2c_id.
	step3. set number of read with a command start flag.
	step4. check the Read Done flag on IRQ register. (R011[1])
	step5. check the read status register. (R431[2:0])
	step6. If fail, retry step1 to step5.
	step7. Read the data from R432,..R439.

1.4.4 client CCH device
	In ISP(Image Signal Processor) camera, it has OX01F ISP clients.
	In raa279971 EVB, it has below clients.
		SiI9135	for HDMI-RX daughter board.
		TC358748 for MIPI-RX

				I2C_ID
				(7bit)
				-----
	raa279974	0x3D
	raa278842	0x44

		 REMOTE_I2C_ID	ALIAS_ID
				(7bit)  (CH0)	(CH1)	(CH2)	(CH3)
				-----	----	----	----	----
	raa279971	0x16	0x10	0x11	0x12	0x13
	SIL9135		0x30	0x20	0x21	0x22	0x23  on 9971_EVB
	TC358748	0x0E	0x30	0x31	0x32	0x33  on 9971_EVB
	OX01F		0x36	0x30	0x31	0x32	0x33  on ISP

	If SoC used (0x10~0x13),(0x20~0x23),(0x30~0x33), we can assign any unused I2C address.

	Below is I2C devices on H3ESK I2C4.

	root@h3ulcb:~# i2cdetect -r 4
	WARNING! This program can confuse your I2C bus, cause data loss and worse!
	I will probe file /dev/i2c-4 using receive byte commands.
	I will probe address range 0x03-0x77.
	Continue? [Y/n] y
		 0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f
	00:          -- -- -- -- -- -- -- -- -- -- -- -- -- 
	10: 10 11 12 13 -- -- -- -- -- -- -- -- -- -- -- -- 
	20: 20 21 22 23 -- -- -- -- -- -- -- -- -- -- -- -- 
	30: 30 31 32 33 -- -- -- -- -- -- -- -- -- UU -- -- 
	40: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
	50: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
	60: -- -- -- -- -- -- -- -- 68 -- UU -- -- -- -- -- 
	70: -- 71 -- -- -- -- -- --      


1.5 Register table

Most chip updates use the download table in raa279974-reg.h.
raa279974-reg.h provide below register tables with V4L2_PIX_FMT_UYVY.

720P60		4CH/4Lane				2CH_4LANE	2CH_2LANE	1CH_2LANE	1CH_1LANE
720P30_74M	4CH/4Lane				2CH_4LANE	2CH_2LANE	1CH_2LANE	1CH_1LANE
720P30_37M	4CH/4Lane	4CH_2LANE	2CH_4LANE	2CH_2LANE	1CH_2LANE	1CH_1LANE
1080P30		4CH/4Lane				2CH_4LANE	2CH_2LANE	1CH_2LANE	1CH_1LANE


1.6 DUMMY mode

If driver can not read raa279974 chip, it enables the dummy mode.
On the dummy mode, driver will not try to access chips.
External I2C or MCU have to initialize chip and enable MIPI.


2 raa279971

The default input for raa279974 is a 720P30 camera that has ISP+raa279971.
If you are using raa279971 EVB, it can support additional 720P60,1080P30.
See below "9971 modes" table.

  9971_cfg  vid_source  vid_media     vid_format
  --------  ----------  ---------     -----------
  [0]       ISP         DVP           720p30
  [1]       (camera)    BT656         720P30 (default)
  [2]                   MIPIRX        NA
  [3]       HDMI        DVP           NA
  [4]       (9971 EVB)  BT656         720p30, 720p60, 1080p30, 720P30_74
  [5]                   MIPIRX(16bit) 720p30, 720p60, 1080p30, 720P30_74


To use raa279971 EVB, assign "vid.source = <1>" and change "vid.media" and "vid.format" on DTS file
For example,
  &i2c4 {
      ...
      raa279974@3d {
          ...
        port@0 {
            reg = <0>;
            raa279972B_ahd0: endpoint@0 {
                virtual-channel = <0>;
                vid.source = <1>;   /* 0:ISP 1:HDMI */
                vid.media = <1>;    /* 0:DVP 1:BT656 2:MIPI_RX */
                vid.format = <0>;   /* 0:720P30 1:720P60 2:1080P30 3:720P59 */
            };
        };
        port@1 {
			...
        };
        port@2 {
			...
        };
        port@3 {
			...
        };
		...
  };

If you are using MIPIRX mode on raa279971 EVB, device driver have to initialize 
SIL9135 first to get the clock for TC358748.

If you want to change vid_source, vid_media, use below command.
    <<Note: select state->input>>
	"v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=[0..5]" 
See "9971_cfg" value on the upper table.
Or use use "v4l2-ctl -d /dev/v4l-subdev1 -L" command to see the 9971_cfg.
The default is ISP(camera)+BT656+720P30. And same as 
	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=1

If you want to select vid_format, use 
`"v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=[0..4]"
	0: 1280X720P30_37M
	1: 1280X720P60
	2: 1920X1080P30
	3: 1280X720P59_94
	4: 1280X720P30_74M
For more detail, see the dv_timings.

To select the channel for "--set-ctrl 9971_cfg=[..]" command, use,
	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '0 -> 4[1]'
	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '1 -> 4[1]'
	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '2 -> 4[1]'
	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '3 -> 4[1]'
If you want to go back the default, use
	v4l2-ctl -d /dev/v4l-subdev1 --s-routing '4 -> 4[1]'
If you want to see the current, use
	v4l2-ctl -d /dev/v4l-subdev1 --g-routing
		4 -> 4 [1]

On the old Yocto BSP, sometimes "--s-routing" command returned with fail.
I just executed it twice.


3 media control type

3.1 soc_camera type

It was used on Yocto BSP 3.31.1 with V3HSK.
From Yocto BSP 4.1.0, we are using media-control type.
All soc_camera type code is removed from 5/24/2023.
The device driver location for soc_camera was 
	drivers/media/i2c/soc_camera/
	drivers/media/platform/soc_camera/

3.2 topology

9974 pad0~pad3 are for AHL input comes from each raa279971.
9974 pad4 is used to send MIPI signal to SoC, and it uses 4 mipi lanes.
9974 pad5 is reserved for CVBS input.

3.2.1 with CSI41
CSI41 HW supports VIN4~VIN4.

     +----+          +----+           +----+              +----+
~~(0)|9971|(1) -> (0)|    |  MIPITX   |    |->(1) => (0)->|VIN4| /dev/video0
     +----+          |    |(4) ==> (0)|CSI2|              +----+ 
     +----+          |    |  4Lane    |    |              +----+
~~(0)|9971|(1) -> (1)|    |           |    |->(2) => (0)->|VIN5| /dev/video1
     +----+          |    |           |    |              +----+
     +----+          |    |           |    |              +----+
~~(0)|9971|(1) -> (2)|9974|           |    |->(3) => (0)->|VIN6| /dev/video2
     +----+          |    |           |    |              +----+  
     +----+          |    |           |    |              +----+
~~(0)|9971|(1) -> (3)|    |           |    |->(4) => (0)->|VIN7| /dev/video3
     +----+          |    |           +----+              +----+
                     |    |           CSI41
          CVBS -> (5)|    |
                     +----+

3.2.2 with CSI40
CSI40 HW supports VIN0~VIN3.

	 +----+			 +----+			  +----+			  +----+
~~(0)|9971|(1) -> (0)|    |  MIPITX   |    |->(1) => (0)->|VIN0| /dev/video0
	 +----+			 |    |(4) ==> (0)|CSI2|			  +----+ 
	 +----+			 |    |	 4Lane	  |    |			  +----+
~~(0)|9971|(1) -> (1)|    |			  |    |->(2) => (0)->|VIN1| /dev/video1
	 +----+			 |    |			  |    |			  +----+
	 +----+			 |    |			  |    |			  +----+
~~(0)|9971|(1) -> (2)|9974|			  |    |->(3) => (0)->|VIN2| /dev/video2
	 +----+			 |    |			  |    |			  +----+  
	 +----+			 |    |			  |    |			  +----+
~~(0)|9971|(1) -> (3)|    |			  |    |->(4) => (0)->|VIN3| /dev/video3
	 +----+			 |    |			  +----+			  +----+
					 |    |           CSI40
		  CVBS -> (5)|    |
					 +----+


And CSI name also can be changed on CSI device driver.
You have to use "media-ctl" to validate the name and the available VIN device.
Each VIN is assigned at /dev/videoN sequentially.
So, if your environment use VIN4~VIN7, it will be /dev/video0~video3.


3.2.1 current media control state
use "media-ctl -p" command.

-----------------------------------<example start>
root@h3ulcb:~# media-ctl -p
Media controller API version 5.10.41
Media device information
------------------------
driver          rcar_vin
model           renesas,vin-r8a7795
serial          
bus info        platform:e6ef4000.video
hw revision     0x0
driver version  5.10.41

Device topology
- entity 1: rcar_csi2 feab0000.csi2 (5 pads, 9 links)
            type V4L2 subdev subtype Unknown flags 0
            device node name /dev/v4l-subdev0
        pad0: Sink
                [fmt:unknown/0x0]
                <- "raa279974 4-003d AHL":4 [ENABLED,IMMUTABLE]
        pad1: Source
                [fmt:unknown/0x0]
                -> "VIN4 output":0 []
                -> "VIN5 output":0 []
                -> "VIN6 output":0 []
        pad2: Source
                [fmt:unknown/0x0]
                -> "VIN4 output":0 []
                -> "VIN5 output":0 []
                -> "VIN7 output":0 []
        pad3: Source
                [fmt:unknown/0x0]
                -> "VIN6 output":0 []
        pad4: Source
                [fmt:unknown/0x0]
                -> "VIN7 output":0 []

- entity 7: raa279974 4-003d AHL (6 pads, 1 link)
            type V4L2 subdev subtype Unknown flags 0
            device node name /dev/v4l-subdev1
        pad0: Sink
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
        pad1: Sink
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
        pad2: Sink
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
        pad3: Sink
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
        pad4: Source
                [fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
                [dv.query:no-lock]
                [dv.current:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
                -> "rcar_csi2 feab0000.csi2":0 [ENABLED,IMMUTABLE]
        pad5: Sink
                [fmt:UYVY8_1X16/720x420 field:interlaced-tb colorspace:smpte170m]
                [dv.caps:BT.656/1120 min:720x480@13500000 max:720x576@13500000 stds:CEA-861,DMT caps:interlaced]

- entity 20: VIN4 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video0
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":1 []
                <- "rcar_csi2 feab0000.csi2":2 []

- entity 24: VIN5 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video1
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":2 []
                <- "rcar_csi2 feab0000.csi2":1 []

- entity 28: VIN6 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video2
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":1 []
                <- "rcar_csi2 feab0000.csi2":3 []

- entity 32: VIN7 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video3
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":2 []
                <- "rcar_csi2 feab0000.csi2":4 []
-----------------------------------<example end>


3.3 Reset media-ctl topology

Use "media-ctl -r"
"9974 pad4" and "csi pad0" is an immutable.
Link between CSI and VIN will be cleared.
You have to re-link CSI and VIN. For example,

	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1-> 'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':2-> 'VIN5 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':3-> 'VIN6 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':4-> 'VIN7 output':0 [1]"



3.4 Select 9974 INPUT (routing option)

The default input is AHL video channels these come from four raa279971 chips.
RAA279974 can receive the CVBS signal. But RAA279974 EVB does not have a physical connector.
If you have CVBS connector and if you want to select CVBS, use below command.
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
And, you have to enable CH0 and 1 MIPI lane.
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 0x11'

RAA279974 is 4CH AHL device. It always has 4CH input, except CVBS on pad5.
When we use "--s-routing" command, the assigned value is saved at "state->input".
The default "state->input" value is pad4(RAA279974_PORT_CSI2) that means AHL mode.
If you select between 0 to 3, device driver will co-work with the assigned channel.
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '2 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '3 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '4 -> 4 [1]'
The last command looks weird, it is for go back the default RAA279974_PORT_CSI2.

This "--s-routing" and "--g-routing" options are implemented with meta-vspauto layer.
	help
		v4l2-ctl v4l2-ctl --help-routing
	get routing
		v4l2-ctl -d  /dev/v4l-subdev1 --g-routing
			0 -> 2 [1]
	set routing(0~3 for AHD(AHL), 4 is default, 5 for AFE(CVBS))

At the raa279974_prove(), state->input has RAA279974_PORT_CSI2.
So, s_ctrl() will skip 9971_cfg=[] execution on the boot-up.

If state->input is RAA279974_PORT_CSI2, device driver work with all 4 channels.
If you assign state->input value from 0 to 3, device driver will co-work with the specific channel(or pad).
For example:
	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=[0..5]
	v4l2-ctl -d /dev/video0 -n
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=<pad>,fps=<fps>
	v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings



3.5 MIPI between "9974" and "CSI" (mipi lane option)

9974 has 4 MIPI lanes, CSI40, CSI41 has 4 MIPI lanes, CSI20 has 2 MIPI lanes.
Assign the maximum value on DTS file. Device driver can reduce the used MIPI lane.
When CSI starts stream-on, it checks the client's MIPI lane number(, and the client's number of channel).

RCar CSI transfer rate is 80Mbps~1.5Gbps(10MBps~198.5MBps). 
But, physically 148.5MBps video has a noisy image.
If user assign 2 MIPI lanes on 4CH 720P30 video, the output will be noisy.

The channel and lane can be assigned with "--s-mbus" option that is modified on meta-vspauto layer.
	help
		v4l2-ctl --help-mbus
	get mbus
		v4l2-ctl -d  /dev/v4l-subdev1 --g-mbus
			CSI2_DPHY noncontinous vc0,vc1,vc2,vc3 1,2,3,4lanes

	set mbus
		the first paramter "5" is for CSI2_DPHY. (Yocto BSP 4.1.0 was "4")
		the second paramter is for clock_mode+virtual_channel+lane, and can be a hex value.
			[9:8]:CLOCK, [9]:non-continuous clock [8]:continuous clock
			[7:4]:VC,    [7]:VC3 [6]:VC2 [5]:VC1 [4]:VC0
			[3..0]:LANE  [3]:Lane3 [2]:Lane2 [1]:Lane1 [0]:Lane0
		If you just want to change the mipi lane, update only [3:0].
		If you just want to change the VC, update only [7:4].
		the CLOCK for RCAR is non-continuous. 

	set 1lane
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 1'
	set 2lanes
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	set 4lanes
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 15'
	set 1ch
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0x10'
	set 2ch
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0x30'
	set 4ch
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0xF0'
	set 4ch 4lane
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0xFF'

The "--g_mbus" use ".g_mbus_config". 
The "--s_mbus" use ".s_mbus_config.
From Yocto BSP 5.1.0, CSI uses ".get_mbus_config" to read tne client's MIPI lane.
I am also using ".get_mbus_config" to read the current number of channels.


2.5.1 v4l2_mbus_type

v4l2_mbus_type is changed from Yocto 4.1.0.
see include/media/v4l2-mediabus.h

#if OLD_Yocto_BSP_3.21.0
 *   enum v4l2_mbus_type {
 *		V4L2_MBUS_PARALLEL,
 *		V4L2_MBUS_BT656,
 *		V4L2_MBUS_CSI1,
 *		V4L2_MBUS_CCP2,
 *		V4L2_MBUS_CSI2,  <====#4
 *   };
 *   --s-mbus '4 1'   for 1lane
 *   --s-mbus '4 3'   for 2lane
 *   --s-mbus '4 767' for NONCONTINUOUS_CLOCK, 4CH, 4LANE
#endif
#if from_Yocto_BSP_4.1.0 (Kernel version ?)
 *   enum v4l2_mbus_type {
 *		V4L2_MBUS_UNKNOWN,
 *		V4L2_MBUS_PARALLEL,
 *		V4L2_MBUS_BT656,
 *		V4L2_MBUS_CSI1,
 *		V4L2_MBUS_CCP2,
 *		V4L2_MBUS_CSI2_DPHY,  <====#5
 *		V4L2_MBUS_CSI2_CPHY,
 *   };
 *  --s-mbus '5 1'   for 1lane
 *  --s-mbus '5 3'   for 2lane(0x003)
 *  --s-mbus '5 15'  for 4lane(0x00F)
 *  --s-mbus '5 16'  for vc0
 *  --s-mbus '5 240'  for vc3,vc2,vc1,vc0(0x0F0)
 *  --s-mbus '5 512'  for non-continuous clock(0x200)
 *  --s-mbus '5 767'  for non-continuous 4ch 4lane(0x2FF)
#endif

Before 4/3/2023, you had to provide all clock+vc+lane items.
Now, you can update only item that you want. The missing item will not be updated.
And, the item on the 2nd parameter can be hexdecimal value.

	For Lane
		--s-mbus '5 0x1' for 1lane
		--s-mbus '5 0x3' for 2lanes(Lane1+Lane2) 
		--s-mbus '5 0xF' for 4lanes(Lane1+Lane2+Lane3+Lane4)
	For VC
		--s-mbus '5 0x10' for vc0
		--s-mbus '5 0xF0' for vc0,vc1,vc2,vc4
	For CLOCK
		--s-mbus '5 0x100' for continuous clock
		--s-mbus '5 0x200' for non-continuous clock
	For non-continuous, 4CH, 4Lane 
		--s-mbus '5 0x2FF'
		--s-mbus '5 767'

3.6 Link CSI to VIN.

CSI name and linkable VIN are different depend on your SoC,DTB, and device driver.
Use "media-ctl -p" to view your environment.
On current, we are using CSI41 that has "rcar_csi2 feab0000.csi2", and linked from VIN4 to VIN7.

example:
	media-ctl -l "'rcar_csi2 feab0000.csi2':1-> 'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':2-> 'VIN5 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':3-> 'VIN6 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':4-> 'VIN7 output':0 [1]"

If you ware using CSI40, it will be,
	media-ctl -l "'rcar_csi2 feaa0000.csi2':1->'VIN0 output':0 [1]"
	media-ctl -l "'rcar_csi2 feaa0000.csi2':2->'VIN1 output':0 [1]"
	media-ctl -l "'rcar_csi2 feaa0000.csi2':3->'VIN2 output':0 [1]"
	media-ctl -l "'rcar_csi2 feaa0000.csi2':4->'VIN3 output':0 [1]"

If you ware using CSI20, it can be,
	media-ctl -l "'rcar_csi2 fea80000.csi2':1->'VIN0 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':2->'VIN1 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':3->'VIN2 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':4->'VIN3 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':5->'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':6->'VIN5 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':7->'VIN6 output':0 [1]"
	media-ctl -l "'rcar_csi2 fea80000.csi2':8->'VIN7 output':0 [1]"


3.7 dv_timings

v4l2 command		linked function		raa279972 function
------------		---------------		------------------
query_dv_timings	.query_dv_timings	raa279972_ops_query_dv_timings()
list-dv-timings		.enum_dv_timings	raa279972_ops_enum_dv_timings()
set-dv-bt-timings	.s_dv_timings		raa279972_ops_s_dv_timings()
get-dv-bt-timings	.g_dv_timings		raa279972_ops_g_dv_timings()
get-dv-timings-cap	.dv_timings_cap		raa279972_ops_dv_timings_cap()

3.7.1 query_dv_timings
It prints the current mode that found by raa279974 HW.

v4l2-ctl -d /dev/v4l-subdev1 --query-dv-timings
        Active width: 1280
        Active height: 720
        Total width: 1650
        Total height: 750
        Frame format: progressive
        Polarities: +vsync +hsync
        Pixelclock: 37125000 Hz (30.00 frames per second)
        Horizontal frontporch: 110
        Horizontal sync: 40
        Horizontal backporch: 220
        Vertical frontporch: 5
        Vertical sync: 5
        Vertical backporch: 20
        Standards: CTA-861
        Flags: framerate is reduced by 1/1.001

3.7.2 list-dv-timings
It prints all supportable timings.

v4l2-ctl -d /dev/v4l-subdev1 --list-dv-timings 4
	0   1280x720P   37125000Hz 30.00fps
	1   1280x720P   74250000Hz 60.00fps
	2   1920x1080P  74250000Hz 30.00fps
	3   1280x720P   74176000Hz 59.94fps
	4   1280x720P   74250000Hz 30.00fps
	5   720x480I	13500000Hz 59.94fps for NTSC
	6   720x576I	13500000Hz 50.00fps for PAL
	7   640x480P	25175000Hz 59.94fps for Invalid

3.7.3 set-dv-bt-timings
It assign the bt-timings. User have to select correct index value.

v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=[0..4]
	0:720P30_37MHz
	1:720P60
	2:1080P30
	3:720P59.94
	4:720P30_74MHz

Use below command if you want to use the QUERYed value
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings query

3.7.3 get-dv-bt-timings
It print the selected bt-timings.

v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings
	DV timings:
        Active width: 1280
        Active height: 720
        Total width: 1650
        Total height: 750
        Frame format: progressive
        Polarities: +vsync +hsync
        Pixelclock: 37125000 Hz (30.00 frames per second)
        Horizontal frontporch: 110
        Horizontal sync: 40
        Horizontal backporch: 220
        Vertical frontporch: 5

The media-ctl --get-dv "'raa279974 4-003d AHL':4" will executes below two functions.
	raa279972_ops_query_dv_timings()
	raa279972_ops_g_dv_timings()


3.7.4 get-dv-timings-cap
It prints the min/max resolution and pixel clock.

v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings-cap 4
	DV timings capabilities:
		Minimum Width: 720
		Maximum Width: 1920
		Minimum Height: 480
		Maximum Height: 1080
		Minimum PClock: 13500000
		Maximum PClock: 74250000
		Standards: CTA-861, DMT
		Capabilities: Progressive


3.8 set Format

It assign the format.
When you execute "set format" command on raa279974, it updates HW register value, 
and re-assign the MIPI speed.

media-ctl -V "'raa279974 4-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
media-ctl -V "'rcar_csi2 feab0000.csi2':0 [fmt:UYVY8_1X16/1280x720 field:none]"

3.8.1 set Format with FPS(Frame Per Sec)

the "media-ctl -V" can assign the FPS option.
It executes set_format first, and then executes s_frame_interval commands.

	media-ctl -V "'raa279972 4-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
	media-ctl -V "'raa279972 4-003d AHL':4 [@1/30 fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'raa279972 4-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none @1/60]" 
	media-ctl -V "'raa279972 4-003d AHL':4 [fmt:UYVY8_1X16/1920x1080 field:none @1/30]" 

To support 59.94Hz, raa279974 use 100/5994.
	media-ctl -V "'raa279974 4-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none @100/5994]" 

If set_format is failed, s_frame_interval will not be executed.

3.8.2 set-subdev-fps

In addition to the "[@1/30]" command that is used on "set format" command, 
we can use "--set-subdev-fps" command to assign FPS.

	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=60
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=59.94

Device driver uses this fps value when it executes "set format" command to update HW.

3.8.3 "set format" with fps issue.

This device driver does not support 1080P60 and 1080P59.94.
The "set format" executes set_format first, and then executes s_frame_interval commands.
	720p30	->	720p60
			->	1080p30
	720p60	->	720p30
			->	1080p30 (fail)
	1080p30	->	720p30
			->	720p60
If the previous format was 720p60 or 720p59.94, move to 720p30 first,
or use --set-dv-bt-timings index=2.


3.9 get format

It print current selected format that was assgined by "set Format" command.

	media-ctl --get-v4l2 "'raa279974 4-003d AHL':4"
		[fmt:UYVY8_1X16/1280x720@100/3000 field:none colorspace:rec709]
	media-ctl --get-v4l2 "'rcar_csi2 feab0000.csi2':0"
		[fmt:UYVY8_1X16/1280x720 field:none]


3.10 subdev commands

v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 4
	ioctl: VIDIOC_SUBDEV_G_FMT (pad=2)
        Width/Height      : 1280/720
        Mediabus Code     : 0x200f (MEDIA_BUS_FMT_UYVY8_1X16)
        Field             : None
        Colorspace        : Rec. 709
        Transfer Function : Default (maps to Rec. 709)
        YCbCr/HSV Encoding: Default (maps to Rec. 709)
        Quantization      : Default (maps to Limited Range)

v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-framesizes pad=4,code=0
	ioctl: VIDIOC_SUBDEV_ENUM_FRAME_SIZE (pad=0)
        Size Range: 1280x720 - 1280x720
        Size Range: 1280x720 - 1280x720
        Size Range: 1920x1080 - 1920x1080
        Size Range: 1280x720 - 1280x720
        Size Range: 1280x720 - 1280x720
        Size Range: 720x480 - 720x480
        Size Range: 720x576 - 720x576
        Size Range: 720x480 - 720x480
        Size Range: 720x576 - 720x576
        Size Range: 640x480 - 640x480

v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fps 4 
	ioctl: VIDIOC_SUBDEV_G_FRAME_INTERVAL (pad=4)
        Frames per second: 30.000 (30/1)

v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=60


3.11 command for CVBS

I do not have CVBS environment. Use below suggestion when you use CVBS.

At first, select CVBS pad.
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
Device driver can support only 1 CVBS and that needs 1 MIPI lane. Adjust mbus.
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0x11'

And the use below command to detect/set/get standard.
	v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc 
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
	v4l2-ctl -d /dev/v4l-subdev1 --get-standard
And the use "set format" command. 
It will update raa279974 chip registers and it provides 13.5MHz pixelrate to CSI.

3.11.1 for NTSC

v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc
media-ctl -V "'raa279974 4-003d AHL':4 [fmt:UYVY8_1X16/720x480 field:interlaced]"
media-ctl -V "'rcar_csi2 feab0000.csi2':0 [fmt:UYVY8_1X16/720x480 field:interlaced]"
./rcar-vin2drm -s 720x480 --field=interlaced
gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink


3.11.2 for PAL
v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
media-ctl -V "'raa279974 4-003d AHL':4 [fmt:UYVY8_1X16/720x576 field:interlaced]"
media-ctl -V "'rcar_csi2 feab0000.csi2':0 [fmt:UYVY8_1X16/720x576 field:interlaced]"
./rcar-vin2drm -s 720x576 --field=interlaced
gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

3.11.3 field-order issue.

The interlaced mode has a field-order. Industry using bottom/top on NTSC and top/bottom on PAL.
Our HW always provides top/bottom.

RCAR CSI using the frame number to detect EVEN/ODD. To reset the frame number as 0,
Execute sw-reset (or mipi-csi reset) when device driver receives ".s_power" ON command.
Do not use xxx_wait() on s_stream ON.


3.11.4 go back to AHL

If you want to go back to AHL, use
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '4 -> 4 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0xff'


3.12 the default command for 720P30 UYVY 4Lane

We provide the default shell script.

	root@h3ulcb:~# ./9974/720p30.sh
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':2->'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':3->'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':4->'VIN4 output':0 [1]"
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=0
	media-ctl -V "'raa279974 4-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"

3.13 GStreamer Command.

On weston, we can use GStreamer. GStream uses "get format" to read the current format.
If you already assign the correct "set command", we can use below simplest command.
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video1 ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video2 ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video3 ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

GStreamer Command(with io-mode=dmabuf)
	gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

3.14 DRM utilities

We provide DRM based utitliies to draw video.
To use, it have to disable Weston. execute below example
	./9972/720p30.sh
	systemctl stop weston@root.service
	./rcar-vin2drm
	./cam-imr-drm
	./cam-imr-drm -N 1 -v /dev/video0 -r /dev/video4
	./cam-imr-drm -N 1 -v /dev/video1 -r /dev/video5
	./cam-imr-drm -N 1 -v /dev/video2 -r /dev/video6
	./cam-imr-drm -N 1 -v /dev/video3 -r /dev/video7

3.15 command for each mode

AHL 4CHs
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '4 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0xf0'
AHL 2CHs
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '4 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0x30'
CVBS 1CH
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0x10'

MIPI Lane
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 1'		/* 1lane */
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'		/* 2lane */
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 15'		/* 4lane */

Link CSI2 to VIN
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':2->'VIN5 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':3->'VIN6 output':0 [1]"
	media-ctl -l "'rcar_csi2 feab0000.csi2':4->'VIN7 output':0 [1]"

720P30(37MHz. default)
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=0
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

720P60
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=1
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

1080P30
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=2
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1920x1080 field:none @1/30]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1920x1080 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

720P59.94
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=59.94
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=3
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @100/5994]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

720P30_74MHz
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=4
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

NTSC
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0x11'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc 
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

PAL
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '5 -> 4 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 0x11'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal 
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/720x576 field:interlaced]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/720x576 field:interlaced]"
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink


4 command for ctrl menu

	v4l2-ctl -d /dev/v4l-subdev1 -l
		User Controls
			brightness   0x00980900 (int)  : min=0 max=255 step=1 default=128 value=128 flags=slider
			contrast     0x00980901 (int)  : min=0 max=255 step=1 default=128 value=128 flags=slider
			saturation   0x00980902 (int)  : min=0 max=255 step=1 default=128 value=128 flags=slider
			hue          0x00980903 (int)  : min=0 max=63 step=1 default=32 value=32 flags=slider
			sharpness    0x0098091b (int)  : min=0 max=15 step=1 default=0 value=0 flags=slider
		Image Processing Controls
			pixel_rate   0x009f0902 (int64): min=1 max=2147,483,647...value=37125000 flags(read-only)
			test_pattern 0x009f0903 (menu) : min=0 max=15 default=0 value=0
			9971_cfg 0x009f0906 (menu)     : min=0 max=5 default=1 value=1

	v4l2-ctl -d /dev/v4l-subdev1 -L
		User Controls
			brightness   0x00980900 (int)  : min=0 max=255 step=1 default=128 value=128 flags=slider
			contrast     0x00980901 (int)  : min=0 max=255 step=1 default=128 value=128 flags=slider
			saturation   0x00980902 (int)  : min=0 max=255 step=1 default=128 value=128 flags=slider
			hue          0x00980903 (int)  : min=0 max=63 step=1 default=32 value=32 flags=slider
			sharpness    0x0098091b (int)  : min=0 max=15 step=1 default=0 value=0 flags=slider
		Image Processing Controls
			pixel_rate   0x009f0902 (int64): min=1 max=2147,483,647...value=37125000 flags(read-only_
			test_pattern 0x009f0903 (menu) : min=0 max=15 default=0 value=0
				0: Disable
				1: 0001 CH3
				2: 0010 CH2
				3: 0011
				4: 0100 CH1
				5: 0101
				6: 0110
				7: 0111
				8: 1000 CH0
				9: 1001
				10: 1010
				11: 1011
				12: 1100
				13: 1101
				14: 1110
				15: 1111 CH0~CH4
			9971_cfg 0x009f0906 (menu)     : min=0 max=5 default=1 value=1
				0: ISP+DVP
				1: ISP+BT656
				2: ISP+MIPIRX
				3: HDMI+DVP
				4: HDMI+BT656
				5: HDMI+MIPIRX

4.1 Test Pattern

If you want to see the test pattern on the normal environemnt, 
	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=15
And then execute gstreamer, or rcar-vin2drm(without weston).
Goback to normal
		v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=0

If video that comes from raa279971 is failed with some reason, we can draw the 
test pattern that is provided from raa279974.
Use "#define USE_TESTPATTERN_IF_FAILED". It is good for debug your system.


5 For u-boot parameter

FYI, my current u-boot parameter is
=> print
baudrate=115200
bootargs=rw root=/dev/nfs rootwait nfsroot=192.168.1.2:/nfs/50900-h3ulcb-weston-base ip=dhcp video=HDMI-A-1:1280x720@60
bootargs_nfs=rw root=/dev/nfs rootwait nfsroot=192.168.1.2:/nfs/50900-h3ulcb-grapicar ip=dhcp
bootargs_sd0=rw root=/dev/mmcblk1p1 rootfstype=ext4 rootwait video=HDMI-A-1:1920x720@60
bootcmd=run bootcmd_sd0
bootcmd_nfs=setenv bootargs ${bootargs_nfs};bootp 0x48080000 Image;tftp 0x48000000 ${dtb};run booti_cmd
bootcmd_sd0=setenv bootargs ${bootargs_sd0};ext2load mmc 0:1 0x48080000 /boot/Image;ext2load mmc 0:1 0x48000000 /boot/${dtb};run booti_cmd
bootdelay=2
bootfile=Image
booti_cmd=booti 0x48080000 - 0x48000000
dtb=r8a779m1-ulcb.dtb
ethact=ethernet@e6800000
ethaddr=2e:09:0A:01:99:53
fdt_high=0xffffffffffffffff
fdtcontroladdr=bbef4350
initrd_high=0xffffffffffffffff
loadaddr=0x58000000
platform=r8a7795
serverip=192.168.1.2
stderr=serial@e6e88000
stdin=serial@e6e88000
stdout=serial@e6e88000
usb_pgood_delay=2000
ver=U-Boot 2020.10 (Jul 20 2022 - 02:42:29 +0000)
video=HDMI-A-1:1280x720@60

You can select, LVDS-1 if you have CeX(ComExpress eXtension board).
	video=LVDS-1:1920x720@60


6 For weston-ini

We can assign Weston output on /etc/xdg/weston/weston.ini.
For example, it you want to use 1280x720, use below,
	[output]
	name = HDMI-A-1
	mode = 1280x720@60

You can stop/start/restart weston with below commands
	# systemctl restart weston
	# systemctl stop weston
	# systemctl start weston

6.1 eframe on Weston
	If you add "eframe=1", it will generate the embedded line for RAA278830.

7 For PLL

We are using input pixel clock to set-up PLL.
Below is an example for 27MHz OSC that was used on raa279972.
Logically, It should be same on raa279974.

7.1 9972 PLL using 27MHz OSC.

N=R0F2[4:0]+1					Pre-Divider
M=R0F3[7:1]+1					Multiplier
VCO=27*M/N						
P1Div=(R0F1[4:0]+1)*2			Port1 Divider
Pmipi=R0F0[7:6] (1,2,4,8)*8		mipi divider
PXL=VCO/P1Div					PixelClock
BCLK=VCO/(Pmipi*8)				MIPI ByteClock for multi-lane

		720P30_74M
		720P60,1080P30	720P30_37M		480P60Hz		NTSC,PAL
		PCLK:74.25MHz	PCLK:37.125		PCLK:27MHz		PCLK:13.5
		UYVY	UYVY	UYVY   UYVY	    UYVY	 UYVY	UYVY
		2Lane  1Lane	2Lane  1Lane	2Lane	1Lane	1Lane
		-----  -----	-----  -----	-----	-----	-----
N:			1	   1		1	   1		1		1		1
M:		   22	  44	   22	  22	 8:16	   16	   16
VCO:	  594   1188	  594	 594  216:432	  432	  432
P1Div:	  4*2	 8*2	  8*2	 8*2  4*2:8*2	  8*2	 16*2
PXL:	74.25  74.25   37.125 37.125	   27	   27	 13.5
Pmipi:	  1*8	 1*8	  2*8	 1*8  1*8:2*8	  1*8	  2*8(Note)
BCLK	74.25  148.5   37.125  74.25	   27	   54	   27

R0F0	   02	  02	   42	  02	   42	   02	   42
R0F1	...03	  07	   07	  07	   07	   07	   07
R0F2	...00	  00	   00	  00	   00	   00	   00
R0F3	...15	  2B	   15	  15	   0F(1E)  0F(1F)  0E
R0F4	...20	  20	   20	  20	   20	   20	   20

7.2 9971 PLL on BT656. VDCLK=2*PCLK		
		 720P60:74.25	720P30:37.125   
		1080P30:74.25
		 720P30:74.25					480P:27	 480I:13.5	480Ix2:27
		------------	----------	 --------	 ---------	-------------
		OSC VDCLK		OSC  VDCLK	  OSC  VDCLK OSC  VDCLK	OSC  VDCLK
		 27	148.5		 27  74.25	   27   54	  27   27	 27   27(Note)
R0F4[0]   0		1		  0		 1		0	 1	   0	1	  0	   1
N		  1		3		  1		 3		1	 2	   1	1	  1	   1
M		 22	   12		 22		12		8	 8	   8	8	  8	   8
VCO	    594   594		594	   297	  216  216	 216  216	216  216
P1	    4*2   4*2		8*2	   4*2	  4*2  4*2	 8*2  8*2	8*2  8*2
PCLK  74.25 74.25	 37.125 37.125	   27   27  13.5 13.5  13.5 13.5

R0F0	 02	   02		 02		02	   02   02	  02   02	02   02
R0F1	 03	   03		 07		03	   03   03	  07   07	07   07
R0F2	 00	   02		 00		02	   00   01	  00   00	00   00
R0F3	 2A	   16		 1A		16	   0E   0E	  0E   0E	0E   0E
R0F4	 20	   21		 20		21	   20   21	  20   21	20   21



8 changed files on Kernel

	arch/arm64/boot/dts/renesas/Makefile
	arch/arm64/boot/dts/renesas/r8a7795-salvator-xs-raa279972.dts
	arch/arm64/boot/dts/renesas/r8a7795.dtsi
	arch/arm64/boot/dts/renesas/salvator-common.dtsi
	arch/arm64/configs/raa279974.config
	drivers/media/i2c/Kconfig
	drivers/media/i2c/Makefile
	drivers/media/i2c/raa279974.c
	drivers/media/i2c/raa279974_reg.h
	drivers/media/i2c/raa279974-ReadMe.txt. (It is me) 
	drivers/media/platform/rcar-vin/rcar-core.c
	drivers/media/platform/rcar-vin/rcar-csi2.c
	drivers/media/platform/rcar-vin/rcar-dma.c
	drivers/media/v4l2-core/Kconfig
	drivers/media/v4l2-core/v4l2-dev.c
	drivers/media/v4l2-core/v4l2-ioctl.c
	drivers/media/v4l2-core/v4l2-subdev.c
	drivers/media/media-entity.c
	include/media/v4l2-ioctl.h
	include/media/v4l2-subdev.h
	include/uapi/linux/media.h
	include/uapi/linux/v4l2-subdev.h


10 format & fps internal

 * If you use media-ctl -V "...[fmt:... @1/xxx]
 * current      new              internal
 * 720P30_37 -> 720P60			 720P:skip 30->60:OK
 *		     -> 1080P30			 1080P:OK  30->30:Skip
 *		     -> 720P59.95		 720P:skip 30->59.95:OK
 *		     -> 720P30_74		 --set-dv-bt-timings index=4
 * 
 * 720P60	-> 720P30			 720P:skip 60->30:OK
 *		    -> 1080P30			 720P60->1080P60 will be failed.
 *								 (use 720P30 and then 1080P30)
 *			-> 720P59.95		 720P:skip 60->59.95:OK
 *			-> 720P30_74		 --set-dv-bt-timings index=4
 *
 * 1080P30	-> 720P30_37M		 1080P30->720P30:OK 30->30:SKIP
 *			-> 720P60			 1080P30->720P30:OK 30->60:OK
 *			-> 720P59.95		 1080P30->720P30:OK 30->59.95:OK
 *			-> 720P30_74		 --set-dv-bt-timings index=4
 *
 * 720P59.95 -> 720P30			 720P59.95:skip(we need 2) 59.95->30:OK.
 *		   -> 720p60			 720P59.95:skip(we need 2) 59.95->60:OK
 *		   -> 1080P30			 720P59.95->1080P60 will be failed.
 *								 (use 720P30 and then 1080P30) 
 *
 * 720P30_74 -> 720P30_37M		 No way to detect current 720P30_74M.
 *								 720P:skip 30->30:skip => Incorrect
								 use --set-dv-bt-timings index=0
 *			-> 720P60			 No way to detect current 720P30_74M.
 *								 720P:skip 30->60:OK 
 *			-> 1080P30			 No way to detect current 720P30_74M.
 *								 720P->1080P will be failed.
								 --set-dv-bt-timings index=2
 *			-> 720P59.95		 No way to detect current 720P30_74M.
 *								 720P:skip 30->59.95:OK

11 multi-format support

RCAR CSI2 can support the multi-format.
the requirement is
	: Same progressive mode.
	: Same pixelformat. We support only V4L2_PIX_FMT_UYVY.

CSI2 device driver reads the pixelrate, number of used MIPI lane, and number of channels from client,
and then calculate the MIPI transfer rate.
So logically, we can combine 720P60 and 1080P30 channles.
If we manually adjust the pixelrate value, we can also combine 720P30(37MHz).

To validate this special case, I made a special program (m-cam-imr-drm).
If CH0 and CH1 are 720P60, and CH2 and CH3 are 1080P30, we can use below commands
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'raa279974 0-003d AHL':2 [fmt:UYVY8_1X16/1920x1080 field:none]"
	media-ctl -V "'raa279974 0-003d AHL':3 [fmt:UYVY8_1X16/1920x1080 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi_01':0 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi_01':3 [fmt:UYVY8_1X16/1920x1080 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi_01':4 [fmt:UYVY8_1X16/1920x1080 field:none]"
	./m-cam-imr-drm

	with below config.txt
		timings_ch0 = 1280 1 110 40 220 720 1 5 5 20 0 0 0 60 0 74250000 3
		timings_ch1 = 1280 1 110 40 220 720 1 5 5 20 0 0 0 60 0 74250000 3
		timings_ch2 = 1920 1 88 44 148 1080 1 4 5 36 0 0 0 30 0 74250000 3
		timings_ch3 = 1920 1 88 44 148 1080 1 4 5 36 0 0 0 30 0 74250000 3

Or we can assign these on DTS.

		port@0 {
			reg = <0>;
			raa279974_ahd0: endpoint@0 {
				virtual-channel = <0>;
				vid.source = <1>;   /* 0:ISP 1:HDMI */
				vid.media = <1>;	/* 0:DVP 1:BT656 2:MIPI_RX */
				vid.format = <1>;   /* 0:720P30 1:720P60 2:1080P30 3:720P59 */
			};
		};
		port@1 {
			reg = <1>;
			raa279974_ahd1: endpoint@1 {
				virtual-channel = <1>;
				vid.source = <1>;   /* test 1   0:ISP 1:HDMI */
				vid.media = <1>;	/* test 1   0:DVP 1:BT656 2:MIPI_RX */
				vid.format = <1>;   /* 0:720P30 1:720P60 2:1080P30 3:720P59 */
			};
		};
		port@2 {
			reg = <2>;
			raa279974_ahd2: endpoint@2 {
				virtual-channel = <2>;
				vid.source = <1>;   /* test 1   0:ISP 1:HDMI */
				vid.media = <1>;	/* test 2   0:DVP 1:BT656 2:MIPI_RX */
				vid.format = <2>;   /* 0:720P30 1:720P60 2:1080P30 3:720P59 */
			};
		};
		port@3 {
			reg = <3>;
			raa279974_ahd3: endpoint@3 {
				virtual-channel = <3>;
				vid.source = <1>;   /* 0:ISP 1:HDMI */
				vid.media = <1>;	/* 0:DVP 1:BT656 2:MIPI_RX */
				vid.format = <2>;   /* 0:720P30 1:720P60 2:1080P30 3:720P59 */
			};
		};


12 Boot message


Starting kernel ...

[    0.000000] Linux version 5.10.41-yocto-standard ....
[    0.000000] Machine model: Renesas H3ULCB-2G AHL 9974 on r8a779m1
[    0.000000] Kernel command line: rw root=/dev/nfs rootwait 
               nfsroot=192.168.1.2:/nfs/50900-h3ulcb-grapicar ip=dhcp 
               video=LVDS-1:1920x720@60


12.1 with 4 ISP camera
[    1.694045] In raa279974_probe
[    1.697135] raa279974 4-003d: chip find @ 3d(8bit:7a) (e66d8000.i2c)
[    1.704028] Renesas raa279974 id:74 rev: 0 is found.
[    1.709098] raa279974 ch0 0:1:0 ch1 0:1:0 ch2 0:1:0 ch3 0:1:0 port4 0 4lanes
[    1.716238] random: fast init done
[    1.756264] Connect 9971 ch0 (16|10) ID:71 Rev:04
[    1.763039] Connect 9971 ch1 (16|11) ID:71 Rev:04
[    1.769809] Connect 9971 ch2 (16|12) ID:71 Rev:04
[    1.776579] Connect 9971 ch3 (16|13) ID:71 Rev:04
[    1.798630] Connect OX01 ch0 (36|30) SW Version 0000
[    1.846228] Connect OX01 ch1 (36|31) SW Version 0000
[    1.893832] Connect OX01 ch2 (36|32) SW Version 0000
[    1.941449] Connect OX01 ch3 (36|33) SW Version 0000
[    2.801698] Finish raa279974_probe

12.2 with dummy
[    1.689959] In raa279974_probe
[    1.693051] raa279974 4-003d: chip find @ 3d(8bit:7a) (e66d8000.i2c)
[    1.699500] WriteTW88 Err i2c send [ff]=0 ret:-6
[    1.704140] raa279974 ***Enable dummy***
[    1.708164] raa279974 ch0 0:1:0 ch1 0:1:0 ch2 0:1:0 ch3 0:1:0 port4 0 4lanes
[    1.715279] Finish raa279974_probe

12.3 without ISP camera
[    1.694445] In raa279974_probe
[    1.697516] raa279974 4-003d: chip find @ 3d(8bit:7a) (e66d8000.i2c)
[    1.704449] Renesas raa279974 id:74 rev: 0 is found.
[    1.709517] raa279974 ch0 0:1:0 ch1 0:1:0 ch2 0:1:0 ch3 0:1:0 port4 0 4lanes
[    1.893870] raa279974_cch_start ch0 Failed
[    1.898105] raa279974_cch_init cch_start Failed on ch0
[    2.048029] raa279974_cch_start ch1 Failed
[    2.052264] raa279974_cch_init cch_start Failed on ch1
[    2.202205] raa279974_cch_start ch2 Failed
[    2.206436] raa279974_cch_init cch_start Failed on ch2
[    2.356381] raa279974_cch_start ch3 Failed
[    2.360616] raa279974_cch_init cch_start Failed on ch3
[    2.413546] raa279974_check_and_set_testpattern ch0 En testpattern
[    2.421560] raa279974_check_and_set_testpattern ch1 En testpattern
[    2.429571] raa279974_check_and_set_testpattern ch2 En testpattern
[    2.437581] raa279974_check_and_set_testpattern ch3 En testpattern
[    2.444574] Finish raa279974_probe

12.4 CSI message
[    2.924132] rcar-csi2 feab0000.csi2: 4 lanes found

12.4 VIN message
[    2.831730] rcar-vin e6ef4000.video: Device registered as video0
[    2.837840] rcar-vin e6ef5000.video: Device registered as video1
[    2.843932] rcar-vin e6ef6000.video: Device registered as video2
[    2.850016] rcar-vin e6ef7000.video: Device registered as video3

12.5 rcar-imr message
[   16.638466] imr fe860000.imr-lx4: IMR device (pdev: -1) registered as /dev/video4
[   16.646432] imr fe870000.imr-lx4: IMR device (pdev: -1) registered as /dev/video5
[   16.655653] imr fe880000.imr-lx4: IMR device (pdev: -1) registered as /dev/video6
[   16.664777] imr fe890000.imr-lx4: IMR device (pdev: -1) registered as /dev/video7

12 cam-imr-drm

It to draw input 4CH video. The IMR driver merge 4 video. DRM draw the merged image to HDMI.
This program is worked with DRM. We have to disable Weston.

h3ulcb login: root
root@h3ulcb:~# 
root@h3ulcb:~# ./9974/720p30.sh 
root@h3ulcb:~# systemctl stop weston@root.service
root@h3ulcb:~# ./cam-imr-drm 
[163.826925]: VSPAuto cam-imr-drm
Options: -l 1 -N 4 -n 6 -z 0
    /dev/video0 => /dev/video4
    /dev/video1 => /dev/video5
    /dev/video2 => /dev/video6
    /dev/video3 => /dev/video7
    vin:1280x720 UYVY vsp:1920x1080 
create_output output conn_id:75 crtc_idx:1 crtc_id:71
[166.669404]: b629b940:[DISP.INIT] libinput interface initialized. fd:7
[166.669641]: b629b940:[DISP.INIT] DRM display interface initialized
[166.669659]: b629b940:[DRM.INIT] output->native = 1
[166.677533]: b629b940:[DRM.INIT] crtc: 1920*1080, mode-valid: 1 (1920*1080@60)
[166.678278]: b629b940:[VIN.INIT] VIN module initialized
[166.678377]: b629b940:[IMR.INIT] IMR module initialized
[166.713648]: b629b940:[VIN.INIT] vin-0 runtime initialized: 1280*720 UYVY buffs:6
texture_create 1920x1080 format:5 [fd=45/0/0] fb_id:94
texture_create 1920x1080 format:5 [fd=47/0/0] fb_id:96
texture_create 1920x1080 format:5 [fd=49/0/0] fb_id:97
[166.718216]: b629b940:[IMR.INIT] IMR-0 initialized: 1920x1080 UYVY buffs:3
[166.718535]: b629b940:[APP.INIT] cam-0 1280x720 (0x0,960x540)
[166.723166]: b629b940:[VIN.INIT] vin-1 runtime initialized: 1280*720 UYVY buffs:6
texture_create 1920x1080 format:5 [fd=58/0/0] fb_id:98
texture_create 1920x1080 format:5 [fd=60/0/0] fb_id:99
texture_create 1920x1080 format:5 [fd=62/0/0] fb_id:100
[166.727596]: b629b940:[IMR.INIT] IMR-1 initialized: 1920x1080 UYVY buffs:3
[166.727866]: b629b940:[APP.INIT] cam-1 1280x720 (0x540,960x540)
[166.732330]: b629b940:[VIN.INIT] vin-2 runtime initialized: 1280*720 UYVY buffs:6
texture_create 1920x1080 format:5 [fd=71/0/0] fb_id:101
texture_create 1920x1080 format:5 [fd=73/0/0] fb_id:102
texture_create 1920x1080 format:5 [fd=75/0/0] fb_id:103
[166.736693]: b629b940:[IMR.INIT] IMR-2 initialized: 1920x1080 UYVY buffs:3
[166.737198]: b629b940:[APP.INIT] cam-2 1280x720 (960x0,960x540)
[166.742217]: b629b940:[VIN.INIT] vin-3 runtime initialized: 1280*720 UYVY buffs:6
texture_create 1920x1080 format:5 [fd=84/0/0] fb_id:104
texture_create 1920x1080 format:5 [fd=86/0/0] fb_id:105
texture_create 1920x1080 format:5 [fd=88/0/0] fb_id:106
[166.746653]: b629b940:[IMR.INIT] IMR-3 initialized: 1920x1080 UYVY buffs:3
[166.746910]: b629b940:[APP.INIT] cam-3 1280x720 (960x540,960x540)
[166.747106]: b629b940:[DISP.INIT] widget [0xaaaae73762f0] initialized
[166.747244]: b629b940:[APP.INIT] application initialized

----------start app_thread--------
type q (or ESC) to Exit
[166.815654]: ad7f81b0:[APP.INIT] app->input_ready:f cam_idx:3
[166.815702]: ad7f81b0:[APP.INIT] app->input_ready:7 cam_idx:0
[166.815722]: ad7f81b0:[APP.INIT] app->input_ready:6 cam_idx:1
[166.815741]: ad7f81b0:[APP.INIT] app->input_ready:4 cam_idx:2
[166.820036]: ae01a1b0:[IMR.INIT] IMR done waiting: 1
[166.820054]: ae01a1b0:[IMR.INIT] IMR cam_idx: 0
[166.820176]: ae01a1b0:[APP.INIT] app->output_ready:f cam_idx:0
[166.820227]: ae01a1b0:[APP.INIT] app->output_ready:e cam_idx:1
[166.820266]: ae01a1b0:[APP.INIT] app->output_ready:c cam_idx:2
[166.820305]: ae01a1b0:[APP.INIT] app->output_ready:8 cam_idx:3
q
getch:[0x71][q]

----------exit app_thread--------

[211.760705]: adff91b0:[DISP.INIT] window[0xaaaae73762f0] thread terminated
[212.294273]: b629b940:[MAIN.INIT] application terminated
ByeBye~~
root@h3ulcb:~# 


13 for V3HSK(or V3MSK)

This device driver was developed on V3HSK and then migrated to H3SK, and H3ESK.
Below is a document for V3HSK.

To use the ComExpress, you have to change CPLD.
And, when we provide V3HSK environment, we changed the Serial to DB9 on raa279974 board.

Visit below link.
	https://www.renesas.com/us/en/products/automotive-products/automotive-system-chips-socs/y-ask-rcar-v3h-r-car-v3h-starter-kit#design_development
	https://www.renesas.com/us/en/document/swo/r-car-v3h-starter-kit-hardware-configurator-update?r=1466331
Download and install "V3H_StarterKit_Configurator.exe" on your Windows PC.
When you execute CPLD tool, do not update version.
Select "On-board peripheral configuration" tab.
	select "SCIF0/HSCIF0_B" on "Connect FT2232H ChA to".
	select "frame CoM-Express connector" on "CSI2 channel 0".
Click "Write CPLD (non-volatile)", and then exit.

If you are using V3MSK, visit
	https://www.renesas.com/us/en/products/automotive-products/automotive-system-chips-socs/y-ask-rcar-v3m-r-car-v3m-starter-kit#design_development
	https://www.renesas.com/us/en/document/sws/v3m-starter-kit-configuration-tool-software?r=1175546
Download and install "V3M Starter Kit Configuration Tool Software" on WIndows PC.

You are ready to use V3HSK. 
Follow-up below steps.
	Build Yocto BSP 4.1.0 "BSPv7". (https://elinux.org/R-Car/Boards/V3HSK)
	Attach "meta-vspauto" layer.
	Rebuild BSP.
	Update IPL and U-Boot parameter.
	Build SDK.
	Prepare TFTP/NFS.
	Update the on board Flash memory.

On ComExpress it uses CSI41 (named as "rcar_csi2 feab0000.csi_01" on BSP 4.1.0) with 4 MIPI Lane.
On CN3, it uses CSI40 (named as "rcar_csi2 feaa0000.csi_00 on BSP 4.1.0) with 2 MIPI Lane.
And raa279974 I2C is linked on I2C0. Name will be "raa279974 0-003d AHL".

	V3HSK on CN3(2lane) use CSI40.
	V3HSK on ComExpress use CSI41.
	V3HSK on ComExpress use CSI40.

DTB
	V3HSK WS2.0				r8a77980-es2-v3hsk-9974.dts
	WS2.0 with CN3, 2Lane	r8a77980-es2-v3hsk-9974-CN3.dts
	V3HSK WS1.0				r8a77980-v3hsk-9974.dts
	V3MSK WS2.0				r8a77970-v3msk-9974.dts
	V3MSK WS1.0				r8a77970-es1-v3msk-9974.dts


13.0 sorry about 

13.0.1 elinux vs renesas BSP

I am using elinux Yocto BSP 4.1.0 BSPv7.
I am failed to implement rcar-imr on renesas BSP.
And renesas BSP still using Kernel 5.4.xx.

13.0.2 deprecated V3HSK, V3MSK.

VSPAuto team (our team) will not support V3HSK and V3MSK.
I am welcome your complaints. This is the “only” way to increase Linux man-power.
And it is a way to let other persons know how　much I am struggling.

13.1 media-ctl value
Depend on SoC, DTB, it can be different. 
Below example is for Yocto BSP4.1.0+V3HSK.

-----------------------------------<example start>
root@v3x:~# media-ctl -p
Media controller API version 5.4.0

Media device information
------------------------
driver		  rcar_vin
model		   renesas,vin-r8a77980
serial		  
bus info		platform:e6ef4000.vin_04
hw revision	 0x0
driver version  5.4.0

Device topology
- entity 1: rcar_csi2 feab0000.csi_01 (5 pads, 9 links)
			type V4L2 subdev subtype Unknown flags 0
			device node name /dev/v4l-subdev0
	pad0: Sink
			[fmt:unknown/0x0]
			<- "raa279974 0-003d AHL":5 [ENABLED,IMMUTABLE]
	pad1: Source
			[fmt:unknown/0x0]
			-> "VIN4 output":0 []
			-> "VIN5 output":0 []
			-> "VIN6 output":0 []
	pad2: Source
			[fmt:unknown/0x0]
			-> "VIN4 output":0 []
			-> "VIN5 output":0 []
			-> "VIN7 output":0 []
	pad3: Source
			[fmt:unknown/0x0]
			-> "VIN6 output":0 []
	pad4: Source
			[fmt:unknown/0x0]
			-> "VIN7 output":0 []

- entity 7: raa279974 0-003d AHL (6 pads, 1 link)
			type V4L2 subdev subtype Unknown flags 0
			device node name /dev/v4l-subdev1
	pad0: Sink
			[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
			[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DM]
	pad1: Sink
			[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
			[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DM]
	pad2: Sink
			[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
			[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DM]
	pad3: Sink
			[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
			[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DM]
	pad4: Source
			[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
			[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DM]
			[dv.detect:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
			[dv.current:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
			-> "rcar_csi2 feab0000.csi_01":0 [ENABLED,IMMUTABLE]
	pad5: Sink
			[fmt:UYVY8_1X16/720x420 field:interlaced-tb colorspace:smpte170m]
			[dv.caps:BT.656/1120 min:720x480@13500000 max:720x576@13500000 stds:CEA-861,DMT caps:interlaced]

- entity 20: VIN4 output (1 pad, 2 links)
			 type Node subtype V4L flags 0
			 device node name /dev/video0
	pad0: Sink
			<- "rcar_csi2 feab0000.csi_01":1 []
			<- "rcar_csi2 feab0000.csi_01":2 []

- entity 24: VIN5 output (1 pad, 2 links)
			 type Node subtype V4L flags 0
			 device node name /dev/video1
	pad0: Sink
			<- "rcar_csi2 feab0000.csi_01":1 []
			<- "rcar_csi2 feab0000.csi_01":2 []

- entity 28: VIN6 output (1 pad, 2 links)
			 type Node subtype V4L flags 0
			 device node name /dev/video2
	pad0: Sink
			<- "rcar_csi2 feab0000.csi_01":1 []
			<- "rcar_csi2 feab0000.csi_01":3 []

- entity 32: VIN7 output (1 pad, 2 links)
			 type Node subtype V4L flags 0
			 device node name /dev/video3
	pad0: Sink
			<- "rcar_csi2 feab0000.csi_01":2 []
			<- "rcar_csi2 feab0000.csi_01":4 []
------------------------------------<example end>

13.2 Link CSI2 to VIN

CSI41 use "rcar_csi2 feab0000.csi_01", and VIN4,VIN5,VIN6,VIN7.
CSI40 use "rcar_csi2 feaa0000.csi_00", and VIN0,VIN1,VIN2,VIN3.

media-ctl -r
media-ctl -l "'rcar_csi2 feab0000.csi_01':1->'VIN4 output':0 [1]"
media-ctl -l "'rcar_csi2 feab0000.csi_01':2->'VIN5 output':0 [1]"
media-ctl -l "'rcar_csi2 feab0000.csi_01':3->'VIN6 output':0 [1]"
media-ctl -l "'rcar_csi2 feab0000.csi_01':4->'VIN7 output':0 [1]"

13.3 set m-bus.

13.3.1 4CH 4Lane
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0xff'
	v4l2-ctl -d /dev/v4l-subdev1 --g-mbus

13.3.1 4CH 2Lane (noisy on my environment)
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0xf3'
	v4l2-ctl -d /dev/v4l-subdev1 --g-mbus


13.3 select format

13.3.1 select 720P30

method1:
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
method2:
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=30
method3:
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=0
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
and set CSI2
	media-ctl -V "'rcar_csi2 feab0000.csi_01':0 [fmt:UYVY8_1X16/1280x720 field:none]"

13.3.2 select 720P60

method1:
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
method2:
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=60
method3:
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=1
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none]"
and set CSI2
	media-ctl -V "'rcar_csi2 feab0000.csi_01':0 [fmt:UYVY8_1X16/1280x720 field:none]"

13.3.3 select 1080P30

method1:
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1920x1080 field:none]"
method2:
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1280x720 field:none"]
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=4,fps=30
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1920x1080 field:none]"
method3:
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=2
	media-ctl -V "'raa279974 0-003d AHL':4 [fmt:UYVY8_1X16/1920x1080 field:none]"
and set CSI2
	media-ctl -V "'rcar_csi2 feab0000.csi_01':0 [fmt:UYVY8_1X16/1920x1080 field:none]"

13.4 I2C device in V3HSK I2C0

 * root@v3x:~# i2cdetect -r 0
 *		0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f
 * 00:			-- -- -- -- -- -- -- -- -- -- -- -- -- 
 * 10: 10 11 12 13 -- -- -- -- -- -- -- -- -- 1d 1e -- 
 * 20: 20 21 22 23 -- -- -- -- -- -- -- -- -- -- -- -- 
 * 30: 30 31 32 33 -- -- -- -- UU UU -- -- UU UU -- UU 
 * 40: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
 * 50: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
 * 60: -- -- -- -- -- -- -- -- -- -- 6a -- -- -- -- -- 
 * 70: 70 71 -- -- -- -- -- --  


14 imr

IMR is an Image Rendering Manager. It is to fix the wide angle camera　distortion.
I am using IMR to merge 4CH video on cam-imr-drm application program.
and it also used to prepare a surround-view on imr-sv application program.
It is assigned on video4,video5,video6,video7.
I recommand, use IMR to fix the distortion, and use OpenGL to merge/surround-view video image.

15. application programs

modeprint		do print DRM information
rcar-vin		just capture video from VINx. To confirm raa279974+CSI2+VINx.
rcar-vin2drm	capture video from VINx and draw on DRM
cam-imr-drm		capture 4CH video and merge with IMR and then draw on DRM
imr-sv			capture 4CH video and make a surround-view with IMR and then draw on Weston.
GStreamer		work on Weston
h3sk-capture	working on H3ESK+raa279972 EVB+CeX(with 2CH MIPI socket).
				When press SW4, save the frame to USB Flash memory with .jpg, .png. .uyvy(raw format)

example:
	./rcar-vin
	./rcar-vin --device 1
	./rcar-vin2drm
	./rcar-vin2drm --device 1

	./rcar-vin -s 1920x1080
	./rcar-vin --device 1 -s 1920x1080
	./rcar-vin2drm -s 1920x1080
	./rcar-vin2drm -s 1920x1080 -S 1920x1080

	./cam-imr-drm
	./cam-imr-drm -s 1920x1080
	./cam-imr-drm -N 1 -v /dev/video0 -r /dev/video4
	./cam-imr-drm -N 1 -v /dev/video1 -r /dev/video5
	./cam-imr-drm -N 1 -v /dev/video2 -r /dev/video6
	./cam-imr-drm -N 1 -v /dev/video3 -r /dev/video7




JUNK code 
=========
static int raa279974_cch_update_remote(struct raa279974_state *state, int info_msg)
{
	int chn;
	int ret;
	
	bk_pr_debug("cch_update_remote\n");

	if(state->is_dummy)
		return 0;
		
	/* BKFYI: It will take care AHD Camera option */
	ret = raa279974_cch_init(state);
	if(ret) {
		bk_pr_err("%s Err cch_init()!!! Stop here !!!\n",__func__);
		return -1;
	}

	for(chn=0; chn < 4; chn++) {
		if(state->vid_source[chn] > 2 /* BK240117 */
		|| state->vid_media[chn] > 2
		|| state->vid_format[chn] > 4) {
			bk_pr_err("%s ch%d Invalid vid source:%d media:%d format:%d\n",
				__func__, chn,
				state->vid_source[chn], state->vid_media[chn], state->vid_format[chn]);
			return -2;
		}

		bk_pr_debug("%s ch%d, source:%d media:%d format:%d \n",  __func__,chn, 
			state->vid_source[chn], state->vid_media[chn], state->vid_format[chn]);
	}

	raa279974_9971_read_id_4ch(state, info_msg);

	for(chn=0; chn < 4; chn++) {
#if 1
		ret = raa279974_cch_download_tables(state, chn, info_msg);
		if(ret) {
			bk_pr_err("%s:%d Err\n", __func__, __LINE__);
			return ret;
		}
#else
		/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
		if(state->cch[chn] != CCH_ENABLED)
			continue;
	
		WriteCC_array(state, chn, Reg_RAA279971_Init);

		if(state->vid_source[chn]==0) {
			/* ISP input */

			if(state->vid_format[chn] != 0) {
				bk_pr_err("%s ch%d Err ISP support only 720P30\n", __func__, chn);
				raa279974_set_testpattern(state, chn, 1, __func__);
				continue;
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
				raa279974_9971_reset_mipirx(state, chn);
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
				raa279974_SIL9135_read_id(state, chn, info_msg);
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
				raa279974_SIL9135_read_id(state, chn, info_msg);
				WriteCC_array(state, chn, Reg_SIL9135_16bitInit);
				ret = raa279974_TC358748_read_id(state, chn, info_msg);

				switch(state->vid_format[chn]) {
				case AHL_VIDEO_ID_1280X720P30_37M:
					//if(ret==0) TC358748 will be failed
					WriteCC_multi_array(state, chn, TC358748_720p30_37M);
					WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_37M);
					break;
				case AHL_VIDEO_ID_1280X720P60:
					//if(ret==0) TC358748 will be failed
					WriteCC_multi_array(state, chn, TC358748_720p60);
					WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
					break;
				case AHL_VIDEO_ID_1920X1080P30:
					//if(ret==0) TC358748 will be failed
					WriteCC_multi_array(state, chn, TC358748_1080p30);
					WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_1080P30);
					break;
				case AHL_VIDEO_ID_1280X720P30_74M: 
					//if(ret==0) TC358748 will be failed
					WriteCC_multi_array(state, chn, TC358748_720p30_74M);
					WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_74M);
					break;
				case AHL_VIDEO_ID_1280X720P59_94:
				default:
					//if(ret==0) TC358748 will be failed
					WriteCC_multi_array(state, chn, TC358748_720p60);
					WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
					break;
				}
				raa279974_9971_reset_mipirx(state, chn);
				break;

			default:
				bk_pr_err("%s ch%d Err HDMI+media:%d\n", __func__, chn, state->vid_media[chn]);
				return -5;
			}
		}
#endif
	}

#ifdef SUPPORT_8842
	/* BKFYI: If it failed, it will has "state->panel=0" */
	tw8842_read_id(state, info_msg);
	tw8842_init(state);
#else
	/* disable TW8842 Panel */
	state->panel = 0;
#endif

#if 1
	for(chn=0; chn < 4; chn++) {
		ret = raa279974_cch_wait_client_signal(state, chn);
		bk_pr_err("%s:%d Err on ch%d\n", __func__, __LINE__, chn);
		//it needs to init all channels.
		
	} //BKTODO 240223
#else
	for(chn=0; chn < 4; chn++) {
		if(state->vid_source[chn] == 1) {
			ret = raa279974_SIL9135_wait(state, chn, 200);
		}
	}
	for(chn=0; chn < 4; chn++) {
		if(state->vid_source[chn] == 1) {
			if(state->vid_media[chn] == 2)
				raa279974_9971_mipirx_wait(state, chn, 200);
		}
	}

	for(chn=0; chn < 4; chn++) {
		/* BKFYI: (state->vid_source[] == 2), AHD does not support CCH */
		if(state->cch[chn] != CCH_ENABLED)
			continue;
			
		ret  = raa279974_9971_wait_signal(state, chn);
		if(ret) {
			if(state->debug == 0)
				return 0;

			if(state->vid_source[chn]==0) {
				/* I can not control OX01F on ISP. Do not enable 9971 testpattern */
				DumpRegisters(state, chn);
				return 0; /* to enable 9974_testpattern */
			}

			/* en 9971 testpattern */
			raa279974_9971_set_testpattern(state, chn, 1);
			ret = raa279974_9971_wait_signal(state, chn);
			if(ret) {
				bk_pr_err("%s ch%d FAIL 9971 TestPattern\n", __func__, chn);
				DumpRegisters(state, chn);
				return 0; /* to enable 9974_testpattern */
			}
		}
	}
#endif

	return 0;
}


static int raa279974_cch_download_tables(struct raa279974_state *state, int chn, int info_msg)
{
	int ret;


	if(state->cch[chn] != CCH_ENABLED)
		return 0;
	if(state->vid_source[chn] == 2) /* AHD does not support CCH */
		return 0;

	WriteCC_array(state, chn, Reg_RAA279971_Init);

	if(state->vid_source[chn]==0) {
		/* ISP input */

		if(state->vid_format[chn] != 0) {
			bk_pr_err("%s ch%d Err ISP support only 720P30\n", __func__, chn);
#if 0 //BKTODO: in this function, focuse on WriteCC_array(). Do not execute other functions
			raa279974_set_testpattern(state, chn, 1, __func__);
#endif
			return -1;	//continue; Please return INVALID!...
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
			raa279974_9971_reset_mipirx(state, chn);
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
			raa279974_SIL9135_read_id(state, chn, info_msg);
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
			raa279974_SIL9135_read_id(state, chn, info_msg);
			WriteCC_array(state, chn, Reg_SIL9135_16bitInit);
			ret = raa279974_TC358748_read_id(state, chn, info_msg);

			switch(state->vid_format[chn]) {
			case AHL_VIDEO_ID_1280X720P30_37M:
				//if(ret==0) TC358748 will be failed
				WriteCC_multi_array(state, chn, TC358748_720p30_37M);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_37M);
				break;
			case AHL_VIDEO_ID_1280X720P60:
				//if(ret==0) TC358748 will be failed
				WriteCC_multi_array(state, chn, TC358748_720p60);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			case AHL_VIDEO_ID_1920X1080P30:
				//if(ret==0) TC358748 will be failed
				WriteCC_multi_array(state, chn, TC358748_1080p30);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_1080P30);
				break;
			case AHL_VIDEO_ID_1280X720P30_74M: 
				//if(ret==0) TC358748 will be failed
				WriteCC_multi_array(state, chn, TC358748_720p30_74M);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P30_74M);
				break;
			case AHL_VIDEO_ID_1280X720P59_94:
			default:
				//if(ret==0) TC358748 will be failed
				WriteCC_multi_array(state, chn, TC358748_720p60);
				WriteCC_array(state, chn, Reg_RAA279971_HDMI_MIPIRX_720P60);
				break;
			}
			raa279974_9971_reset_mipirx(state, chn);
			break;

		default:
			bk_pr_err("%s ch%d Err HDMI+media:%d\n", __func__, chn, state->vid_media[chn]);
			return -5;
		}
	}
	return 0;
}

raa279974_cch_update_remote
if wrong configuration, do nothing. only print error message
If 9971 wait is failed, skip calibration
do csi_reset
check_and_set_testpattern.


Add max_chn and replace "4"
	for(chn=0; chn < 4; chn++)

static int get_max_channels(struct raa279974_state *state)
{
	if(state->vc == 0x01)
		return 1;
	if(state->vc == 0x03)
		return 2;
		
	return 4; /* default */
}


static int is_multi_format(struct raa279974_state *state)
{
	int chn;
	int max_chn = get_max_channels(state);

	for(chn=1; chn < max_chn; chn++) {
		if(state->vid_format[0] != state->vid_format[chn])
			return 1;
	}
	return 0;
}


static char *which_to_str(int which)
{
	if(which)   return "Active";
	else		return "Try";
}

sdformat->which ? "Active": "Try", //which_to_str(sdformat->which),

static void code_to_str(u32 code, char *p)
{
	if(code==MEDIA_BUS_FMT_UYVY8_1X16)  { strcpy(p, "UYVY_1X16");   return; }	//0x200f
	if(code==MEDIA_BUS_FMT_YUYV8_1X16)  { strcpy(p, "YUYV8_1X16");  return; }	//0x2011
	if(code==MEDIA_BUS_FMT_BGR888_1X24) { strcpy(p, "BGR888_1X24"); return; }	//0x1013
	if(code==MEDIA_BUS_FMT_RGB888_1X24) { strcpy(p, "RGB888_1X24"); return; }	//0x100a
	if(code==MEDIA_BUS_FMT_UYVY8_2X8)   { strcpy(p, "UYVY_2X8");    return; }	//0x2006
	if(code==MEDIA_BUS_FMT_YUYV8_2X8)   { strcpy(p, "YUYV8_2X8");   return; }	//0x2008
	sprintf(p, "unknown:0x%04x",p_format->code);
}

static void field_to_str(u32 field, char *p)
{
	if(field == V4L2_FIELD_ANY)			  { strcpy(p,"ANY:0");           return; }
	if(field == V4L2_FIELD_NONE)		  { strcpy(p,"NONE:1");          return; }
	if(field == V4L2_FIELD_INTERLACED)	  { strcpy(p,"INTERLACED:4");    return; }
	if(field == V4L2_FIELD_ALTERNATE)	  { strcpy(p,"ALTERNATE:7");     return; }
	if(field == V4L2_FIELD_INTERLACED_TB) { strcpy(p,"INTERLACED_TB:8"); return; }
	if(field == V4L2_FIELD_INTERLACED_BT) { strcpy(p,"INTERLACED_BT:9"); return; }
	sprintf(p," unknown:%d",p_format->field);
}






