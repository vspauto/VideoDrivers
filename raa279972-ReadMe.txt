RAA279972 ReadMe

By Brian Kang
Date: 5/30/2023

Source code use TAB:4. Adjust TAB:4 on your editor.

9972 receives AHL signal from raa279971, and sends MIPI signal to SoC.
The maximum MIPI lane is "2".
9972 can support "BGR", but device driver supports only V4L2_PIX_FMT_UYVY.
9972 device driver can support CVBS input, but raa279972 EVB does not have CVBS connector.

It based on 
	Yocto BSP 5.9.0
	Kernel 5.10.41
	HW H3ESK+CeX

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
So, Device driver tried once more, and if it keep failed, it tried with 
i2c_smbus_write_byte_data() that is 100KHz.
Now, that SKIP_I2C_RETRY_ROUTINE is renamed as DO_I2C_RETRY_ROUTINE, and removed.
This option also effects on CCH.

1.3 Client I2C device

EAA279972 EVB(Evaluation Board) has RAA278842 that can connect 1080P(or 720P) Panel.
To use, you have to assign 1080 or 720 at "panel=<...>" on DTB.
If you do not want, remove "#define SUPPORT_8842".

1.4 Control Channel (CCH)

raa279972 communicates with raa279971 with CCH.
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
	use REMOTE_I2C_ID.
	max 8 bytes.
	step1. clear IRQ.
	step2. set remote_idx, remote_i2c_id.
	step3. set number of read with a command start flag.
	step4. check the Read Done flag on IRQ register. (R011[1])
	step5. check the read status register. (R431[2:0])
	step6. If fail, retry step1 to step5.
	step7. Read the data from R432,..R439.

1.4.4 client CCH device
	In raa279971 EVB, it has below clients.
	SiI9135	for HDMI-RX daughter board.
	TC358748 for MIPI-RX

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
				(7bit)  (CH0)
				-----	----
	raa279971	0x16	0x16
	SIL9135		0x30	0x30  on 9971_EVB
	TC358748	0x0E	0x0E  on 9971_EVB
	OX01F		0x36	0x34  on ISP

	If SoC used (0x10~0x13),(0x20~0x23),(0x30~0x33), we can assign any unused I2C address.

	Below is I2C devices on H3ESK I2C4.

	root@h3ulcb:~# i2cdetect -r 4
	WARNING! This program can confuse your I2C bus, cause data loss and worse!
	I will probe file /dev/i2c-4 using receive byte commands.
	I will probe address range 0x03-0x77.
	Continue? [Y/n] y
		 0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f
	00:          -- -- -- -- -- -- -- -- -- -- -- -- -- 
	10: -- -- -- -- -- -- 16 -- -- -- -- -- -- -- -- -- 
	20: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
	30: -- -- -- -- 34 --    -- -- -- -- -- -- UU -- -- 
	40: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
	50: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
	60: -- -- -- -- -- -- -- -- 68 -- UU -- -- -- -- -- 
	70: -- 71 -- -- -- -- -- --      

1.5 Register table

Most chip updates use the download table in raa279972-reg.h.

	720P30_37M		2Lane	1Lane
	720P60			2Lane	1lane
	1080P30			2Lane	1Lane
	720P59.94						Use 720P60 and overwite FsCDTO table
	720P30_74M		2Lane	1Lane
	720P_GM					1lane

	480P			2lane	1lane
	480I					1lane
	576I					1lane
	VGA				2lane	1lane
	NTSC			2lane	1lane
	PAL				2Lane	1lane

	8842							1080P and 720P


1.6 DUMMY mode

If driver can not read raa279972 chip, it enables the dummy mode.
On the dummy mode, driver will not try to access chips.
External I2C or MCU have to initialize chip and enable MIPI.


2 raa279971

The default input for raa279972 is a 720P30 camera that has ISP+raa279971.
If you are using raa279971 EVB, it can support additional 720P60,1080P30.
See below "9971 modes" table.

  9971_cfg  vid_source  vid_media     vid_format
  --------  ----------  ---------     -----------
  [0]       ISP         DVP           720p30
  [1]       (camera)    BT656         720P30 (default)
  [2]                   MIPIRX        NA
  [3]       HDMI        DVP           NA
  [4]       (9971 EVB)  BT656         720p30, 720p60, 1080p30
  [5]                   MIPIRX(16bit) 720p30, 720p60, 1080p30


To use raa279971 EVB, assign "vid.source = <1>" and change "vid.media" and "vid.format" on DTS file
For example,
  &i2c4 {
      ...
      raa279972@3d {
          ...
          vid.source = <1>;   /* 0:ISP 1:HDMI */
          vid.media = <1>;    /* 0:DVP 1:BT656 2:MIPI_RX */
          vid.format = <0>;   /* 0:720P30 1:720P60 2:1080P30 3:720P59 */
          ...
       };
  };

If you are using MIPIRX mode on raa279971 EVB, device driver have to initialize 
SIL9135 first to get the clock for TC358748.

If you want to change vid_source, vid_media, use below command.
	"v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl 9971_cfg=[0..5]" 
See "9971_cfg" value on the upper table.
Or use use "v4l2-ctl -d /dev/v4l-subdev1 -L" command to see the 9971_cfg.

If you want to select vid_format, use 
`"v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=[0..4]"
	0: 1280X720P30_37M
	1: 1280X720P60
	2: 1920X1080P30
	3: 1280X720P59_94
	4: 1280X720P30_74M
For more detail, see the dv_timings.

3 media control type

3.1 soc_camera type

It was used on Yocto BSP 3.31.1 with V3HSK.
From Yocto BSP 4.1.0, we are using media-control type.
All soc_camera type code is removed from 5/24/2023.
The device driver location for soc_camera was 
	drivers/media/i2c/soc_camera/
	drivers/media/platform/soc_camera/


3.2 topology

                         +----+           +----+           +----+
       +-----+    AHL    |    | MIPITX    |    |(1) ==> (0)|VIN0|
 ~~~(0)|9971 |(1) ==> (0)|    |(2) ==> (0)|mipi|           +----+
       +-----+           |9972| 2Lane     |csi |(2)  ~~~    VIN1
                 CVBS (1)|    |           |    |(3)  ~~~    VIN2
                         |    |           |    |(4)  ~~~    VIN3
                         +----+           +----+

9972 pad0 is for AHL input comes from raa279971.
9972 pad1 is reserved for CVBS input.
9972 pad2 is used to send MIPI signal to SoC, and it uses 2 mipi lanes.

CSI40 HW supports VIN0~VIN3.
CSI41 HW supports VIN4~VIN4.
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
                <- "raa279972 4-003d AHL":2 [ENABLED,IMMUTABLE]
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

- entity 7: raa279972 4-003d AHL (3 pads, 1 link)
            type V4L2 subdev subtype Unknown flags 0
            device node name /dev/v4l-subdev1
        pad0: Sink
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT ]
        pad1: Sink
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT ]
        pad2: Source
                [fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT ]
                [dv.detect:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
                [dv.current:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
                -> "rcar_csi2 feab0000.csi2":0 [ENABLED,IMMUTABLE]

- entity 17: VIN4 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video0
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":1 []
                <- "rcar_csi2 feab0000.csi2":2 []

- entity 21: VIN5 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video1
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":2 []
                <- "rcar_csi2 feab0000.csi2":1 []

- entity 25: VIN6 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video2
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":1 []
                <- "rcar_csi2 feab0000.csi2":3 []

- entity 29: VIN7 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video3
        pad0: Sink
                <- "rcar_csi2 feab0000.csi2":2 []
                <- "rcar_csi2 feab0000.csi2":4 []

root@h3ulcb:~#
-----------------------------------<example end>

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
bus info		platform:e6ef0000.vin_00
hw revision	 0x0
driver version  5.4.0

Device topology
- entity 1: rcar_csi2 feaa0000.csi_00 (5 pads, 3 links)
			type V4L2 subdev subtype Unknown flags 0
			device node name /dev/v4l-subdev0
		pad0: Sink
				[fmt:unknown/0x0]
				<- "raa279972 0-003d AHL":2 [ENABLED,IMMUTABLE]
		pad1: Source
				[fmt:unknown/0x0]
				-> "VIN0 output":0 []
		pad2: Source
				[fmt:unknown/0x0]
				-> "VIN0 output":0 []
		pad3: Source
				[fmt:unknown/0x0]
		pad4: Source
				[fmt:unknown/0x0]

- entity 7: raa279972 0-003d AHL (3 pads, 1 link)
			type V4L2 subdev subtype Unknown flags 0
			device node name /dev/v4l-subdev1
		pad0: Sink
				[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
		pad1: Sink
				[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
		pad2: Source
				[fmt:UYVY8_1X16/1280x720@1/30 field:none colorspace:rec709]
				[dv.caps:BT.656/1120 min:720x480@13500000 max:1920x1080@74250000 stds:CEA-861,DMT caps:progressive]
				[dv.detect:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
				[dv.current:BT.656/1120 1280x720p30 (1650x750) stds:CEA-861 flags:reduced-fps]
				-> "rcar_csi2 feaa0000.csi_00":0 [ENABLED,IMMUTABLE]

- entity 17: VIN0 output (1 pad, 2 links)
			 type Node subtype V4L flags 0
			 device node name /dev/video0
		pad0: Sink
				<- "rcar_csi2 feaa0000.csi_00":1 []
				<- "rcar_csi2 feaa0000.csi_00":2 []
------------------------------------<example end>

3.3 Reset media-ctl topology

Use "media-ctl -r"
"9972 pad2" and "csi pad0" is an immutable. 
Link between CSI and VIN will be cleared.


3.4 Select 9972 INPUT (routing option)

The default input is AHL that comes from raa279971.
RAA279972 can receive the CVBS signal that does not have a physical connector on RAA279972 EVB.
If you have CVBS connector and if you want to select CVBS, use below command.

	help
		v4l2-ctl v4l2-ctl --help-routing
	get routing
		v4l2-ctl -d  /dev/v4l-subdev1 --g-routing
			0 -> 2 [1]
	set routing(0 for AHD(AHL), 1 for AFE(CVBS))
		v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
		v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'

This "--s-routing" and "--g-routing" options are implemented with meta-vspauto layer.


3.5 MIPI between "9972" and "CSI" (mipi lane option)

9972 has 2 MIPI lanes, CSI40, CSI41 has 4 MIPI lanes, CSI20 has 2 MIPI lanes.
Assign the maximum value on DTS file. Device driver can reduce the used MIPI lane.
When CSI starts stream-on, it checks the client's MIPI lane number.
So, assign "4" on CSI40 and CSI41, and assign "2" on raa279972.
To control MIPI interface, use "--s-mbus" option that is modified on meta-vspauto layer.

	help
		v4l2-ctl --help-mbus
	get mbus
		v4l2-ctl -d  /dev/v4l-subdev1 --g-mbus
			CSI2_DPHY noncontinous vc0 1,2lanes
	set 1lane
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 1'
	set 2lane
		v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'

	the first paramter "5" is for CSI2_DPHY. (Yocto BSP 4.1.0 was "4")
	the second paramter is for clock_mode+virtual_channel+lane, and can be a hex value.
		[9:8]:CLOCK, [9]:non-continuous clock [8]:continuous clock
		[7:4]:VC,    [7]:VC3 [6]:VC2 [5]:VC1 [4]:VC0
		[3..0]:LANE  [3]:Lane3 [2]:Lane2 [1]:Lane1 [0]:Lane0

	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 531'	 for noncontinous+VC0+2Lane
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 529'	 for noncontinous+VC0+1Lane
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0x213'	 for noncontinous+VC0+2Lane
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 0x211'	 for noncontinous+VC0+1Lane

	If you just want to change the mipi lane, update only [3:0].
	If you just want to change the VC, update only [7:4].

From Yocto BSP 5.1.0, CSI uses ".get_mbus_config" to read tne clients MIPI lane.
The "--g_mbus" use ".g_mbus_config". The "--s_mbus" use ".s_mbus_config.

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
 * For non-continus, 1CH, 2Lane 
 *  --s-mbus '5 0x213'
 *  --s-mbus '5 531'
 *



3.6 Link CSI to VIN.

CSI name and linkable VIN are different depend on your SoC,DTB, and device driver.
Use "media-ctl -p" to view your environment.
On current, we are using CSI41 that has "rcar_csi2 feab0000.csi2", and linked to VIN4.

example:
	media-ctl -l "'rcar_csi2 feab0000.csi2':1-> 'VIN4 output':0 [1]"

If you ware using CSI40, Yocto BSP 4.1.0, it will be,
	media-ctl -l "'rcar_csi2 feaa0000.csi_00':1->'VIN0 output':0 [1]"


3.7 dv_timings

v4l2 command		linked function		raa279972 function
------------		---------------		------------------
query_dv_timings	.query_dv_timings	raa279972_ops_query_dv_timings()
list-dv-timings		.enum_dv_timings	raa279972_ops_enum_dv_timings()
set-dv-bt-timings	.s_dv_timings		raa279972_ops_s_dv_timings()
get-dv-bt-timings	.g_dv_timings		raa279972_ops_g_dv_timings()
get-dv-timings-cap	.dv_timings_cap		raa279972_ops_dv_timings_cap()

3.7.1 query_dv_timings
It prints the current mode that found by raa279972 HW.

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

	v4l2-ctl -d /dev/v4l-subdev1 --list-dv-timings 2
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

The media-ctl --get-dv "'raa279972 0-003d AHL':2" will executes below two functions.
	raa279972_ops_query_dv_timings()
	raa279972_ops_g_dv_timings()


3.7.4 get-dv-timings-cap
It prints the min/max resolution and pixel clock.

	v4l2-ctl -d /dev/v4l-subdev1 --get-dv-timings-cap 2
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

It assigns the format.
When you execute "set format" command on raa279972, it updates HW register value, 
and re-assign the MIPI speed.

media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
media-ctl -V "'rcar_csi2 feab0000.csi2':0 [fmt:UYVY8_1X16/1280x720 field:none]"

3.8.1 set Format with FPS(Frame Per Sec)

the "media-ctl -V" can assign the FPS option.
It executes set_format first, and then executes s_frame_interval commands.
If set_format is failed, s_frame_interval will not be executed.

	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
	media-ctl -V "'raa279972 4-003d AHL':2 [@1/30 fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/60]" 
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1920x1080 field:none @1/30]" 

To support 59.94Hz, raa279972 use 100/5994.
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @100/5994]" 


3.8.2 set-subdev-fps

In addition to the "[@1/30]" command that is used on "set format" command, 
we can use "--set-subdev-fps" command to assign FPS.

	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=59.94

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

	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
		[fmt:UYVY8_1X16/1280x720@100/3000 field:none colorspace:rec709]
	media-ctl --get-v4l2 "'rcar_csi2 feab0000.csi2':0"
		[fmt:UYVY8_1X16/1280x720 field:none]


3.10 subdev commands

v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fmt 2
	ioctl: VIDIOC_SUBDEV_G_FMT (pad=2)
        Width/Height      : 1280/720
        Mediabus Code     : 0x200f (MEDIA_BUS_FMT_UYVY8_1X16)
        Field             : None
        Colorspace        : Rec. 709
        Transfer Function : Default (maps to Rec. 709)
        YCbCr/HSV Encoding: Default (maps to Rec. 709)
        Quantization      : Default (maps to Limited Range)

v4l2-ctl -d /dev/v4l-subdev1 --list-subdev-framesizes pad=2,code=0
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

v4l2-ctl -d /dev/v4l-subdev1 --get-subdev-fps 2 
	ioctl: VIDIOC_SUBDEV_G_FRAME_INTERVAL (pad=2)
        Frames per second: 30.000 (30/1)

v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60


3.11 command for CVBS

At first, select CVBS pad.
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
And use the below command to detect/set/get standard.
	v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc 
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
	v4l2-ctl -d /dev/v4l-subdev1 --get-standard
And the use "set format" command.


3.12 the default command for 720P30 UYVY 2Lane

We provide the default shell script.

	root@h3ulcb:~# ./9972/720p30.sh
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=0
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"

3.13 GStreamer Command.

On weston, we can use GStreamer. If you already assign correct "set command", 
we can use below simplest command.
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

GStreamer Command(with io-mode=dmabuf)
	gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink
	gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

3.14 DRM utilities

We provide DRM based utitliies to draw video.
To use, it have to disable Weston. execute below example
	./9972/720p30.sh
	systemctl stop weston@root.service
	./rcar-vin2dr,
	./cam-imr-drm -N 1 -v /dev/video0 -r /dev/video4

3.15 command for each mode

Sometimes "--s-routing" command returned with fail, on the old environment.
I just execute it twice.

command for 720P60 2Lane
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=1
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

command for 1080P30 2Lane
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=2
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1920x1080 field:none @1/30]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1920x1080 field:none]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

command for 720P30_37M 2Lane (default)
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=3
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

command for 720P30_74M 2Lane
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=30
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=0
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/30]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

command for 720P59.94 2Lane
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=59.94
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=4
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @100/5994]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

command for NTSC
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 1'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 1'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc 
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

command for PAL
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '4 1'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '4 1'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '1 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/720x576 field:interlaced]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/720x576 field:interlaced]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink

command for 480P 2Lane(under development, removed)
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 3'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=7
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/720x480 field:none @1/60]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:none]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! waylandsink

command for 480I(under development, removed)
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':1->'VIN4 output':0 [1]"
	v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '5 1'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-mbus '5 1'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d  /dev/v4l-subdev1 --s-routing '0 -> 2 [1]'
	v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60
	v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=5
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/720x480 field:interlaced]"
	media-ctl --get-v4l2 "'raa279972 4-003d AHL':2"
	gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink


3.16 VirtualChannel example on 720P 2Lane

VC1
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':2->'VIN1 output':0 [1]"
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 35'    /* 0x23 */
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 35'
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video1 ! Waylandsink
VC2
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':3->'VIN2 output':0 [1]"
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 67'     /* 0x43 */
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 67'
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video2 ! Waylandsink
VC3
	media-ctl -r
	media-ctl -l "'rcar_csi2 feab0000.csi2':4->'VIN3 output':0 [1]"
	v4l2-ctl -d /dev/v4l-subdev0 --s-mbus '5 131'     /* 0x83 */
	v4l2-ctl -d /dev/v4l-subdev1 --s-mbus '5 131'
	media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
	media-ctl -V "'rcar_csi2 feab0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
	gst-launch-1.0 v4l2src device=/dev/video3 ! Waylandsink


4 command for ctrl menu

	v4l2-ctl -d /dev/v4l-subdev1 -l
		User Controls
			brightness 0x00980900 (int)    : min=0 max=255 step=1 default=128 value=128 flags=slider
			contrast 0x00980901 (int)      : min=0 max=255 step=1 default=128 value=128 flags=slider
			saturation 0x00980902 (int)    : min=0 max=255 step=1 default=128 value=128 flags=slider
			hue 0x00980903 (int)           : min=0 max=63 step=1 default=32 value=32 flags=slider
			sharpness 0x0098091b (int)     : min=0 max=15 step=1 default=0 value=0 flags=slider
		Image Processing Controls
			pixel_rate 0x009f0902 (int64)  : min=1 max=2147,483,647...value=37125000 flags =read-only
			test_pattern 0x009f0903 (menu) : min=0 max=1 default=0 value=0
			9971_cfg 0x009f0906 (menu)     : min=0 max=5 default=1 value=1

	v4l2-ctl -d /dev/v4l-subdev1 -L
		User Controls
			brightness 0x00980900 (int)    : min=0 max=255 step=1 default=128 value=128 flags=slider
			contrast 0x00980901 (int)      : min=0 max=255 step=1 default=128 value=128 flags=slider
			saturation 0x00980902 (int)    : min=0 max=255 step=1 default=128 value=128 flags=slider
			hue 0x00980903 (int)           : min=0 max=63 step=1 default=32 value=32 flags=slider
			sharpness 0x0098091b (int)     : min=0 max=15 step=1 default=0 value=0 flags=slider
		Image Processing Controls
			pixel_rate 0x009f0902 (int64)  : min=1 max=2147,483,647...value=37125000 flags =read-only
			test_pattern 0x009f0903 (menu) : min=0 max=1 default=0 value=0
				0: Disabled
				1: Enable
			9971_cfg 0x009f0906 (menu)     : min=0 max=5 default=1 value=1
				0: ISP+DVP
				1: ISP+BT656
				2: ISP+MIPIRX
				3: HDMI+DVP
				4: HDMI+BT656
				5: HDMI+MIPIRX

4.1 Test Pattern

If you want to see the test pattern on the normal environemnt, 
	v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=1
And then execute gstreamer, or rcar-vin2drm(without weston).
Goback to normal
		v4l2-ctl -d /dev/v4l-subdev1 --set-ctrl test_pattern=0

If video that comes from raa279971 is failed with some reason, we can draw the 
test pattern that is provided from raa279972.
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

You can select, LVDS-1.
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


7 For PLL

We are using the input pixel clock to set-up PLL.
Below example is for 27MHz OSC.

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
	arch/arm64/configs/raa279972.config (or raa279974.config)
	drivers/media/i2c/Kconfig
	drivers/media/i2c/Makefile
	drivers/media/i2c/raa279972.c
	drivers/media/i2c/raa279972_reg.h
	drivers/media/i2c/raa279972-ReadMe.txt. (It is me) 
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


9. For CVBS field-order

Use sw-reset on .s_power to reset the frame number.
Do not use xxx_wait() on s_stream ON.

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
 * 720P59.95 -> 720P30			 720P59.95:skip(So, we need twice) 59.95->30:OK.
 *			 -> 720p60			 720P59.95:skip(So, we need twice) 59.95->60:OK
 *			 -> 1080P30			 720P59.95->1080P60 will be failed.
 *								 (use 720P30 and then 1080P30) 
 *
 * 720P30_74 -> 720P30_37M		 No way to detect current 720P30_74M.
 *								 720P:skip 30->30:skip => Incorrect
								 (use --set-dv-bt-timings index=0)
 *			-> 720P60			 No way to detect current 720P30_74M.
 *								 720P:skip 30->60:OK 
 *			-> 1080P30			 No way to detect current 720P30_74M.
 *								 720P->1080P will be failed.
								 (use --set-dv-bt-timings index=2)
 *			-> 720P59.95		 No way to detect current 720P30_74M.
 *								 720P:skip 30->59.95:OK


231117.
Remove the wait frame.
	from 
		R375[7]=1, R389[7:0]=4.
	To
		R375[7]=0, R389[7:0]=0.
Issue
	LP11 check time is reduced to 35ms on 9/29/2023.
	When I reduce LP11 check time from ? to 35ms, only 20% successed.
	If I retry rcsi2_wait_phy_start(), it needs 1 more.
	
	I found the wait frame generates the Field-order issue when I tested the Field-Order on raa279974.

Result:
	Use
		R375[7]=0, R389[7:0]=0.
		
Issue:
	Customer complain the MIPI signale when they disconnect/connect Camera.
	We tested it with R102[2:0]=  ( from D0, to D2, and then D0) and it also needs R002[4] toggle.
Solution
	R379[5]=0.	
