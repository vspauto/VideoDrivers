ReadMe.txt
==========

Last Modified 1/23/2010


Kernel Compile
==============
cd ~/rcar/32100/salvator-x
export WORK=`pwd`
source poky/oe-init-build-env
cd ~/rcar/32100/salvator-x/build/tmp/work-shared/salvator-x/kernel-source
export LINUX=`pwd`
cd $WORK/build

bitbake linux-renesas -f -c menuconfig
bitbake linux-renesas -f -c compile
bitbake linux-renesas -f -c deploy
cp tmp/deploy/images/salvator-x/Image /tftpboot/32100-salvator
cp tmp/deploy/images/salvator-x/r8a7795-salvator-xs-tw8842.dtb /tftpboot/32100-salvator



sudo -i
cd /nfs/32100-salvator/home/root
cp /home/bkang/rcar/32100/salvator-x/build/tmp/work-shared/salvator-x/kernel-source/drivers/media/i2c/tw8842/tw8842.py  .

cp /home/bkang/rcar/32100/salvator-x/build/tmp/work-shared/salvator-x/kernel-source/drivers/media/i2c/tw8842/tw8842.py  .


TW8842 Default on Factory
==============
J3 3.3V for mipirx
SW1 All_OFF
SW2 All_ON
SW3 All_ON
SW4 All_OFF




TW8842 EVB modification on Rev1.
=======================

1. Remove 1.8V I2C
    Remove U12, R84,R85.
2. Remove MCU I2C0 and I2C1
    Remove R117,R118 and R123,R124.
3. Connect I2C0 and I2C1
    Connect J20 and J21.        
4. Connect 1080P Panel on CN6.

TW8842 EVB modification on Rev1.1
=======================
1. Remove 1.8V I2C
	Remove U12, Remove R84,R85.
2. Remove MCU I2C0 and I2C1
    Remove R117,R118 and R123,R124.
3. Connect I2C0
	Connect J20 
4. Add J15

SW5 OFF-OFF	
	(ON-OFF generates 
		i2c-rcar e66d8000.i2c: error, 
		pca953x 4-0020: failed writing register
		pca953x: probe of 4-0020 failed with error -110)
SW6 OFF-OFF-ON-OFF.


With 1.8V, see below error.
-------------------------
[    2.407055] i2c /dev entries driver
[    2.421780] cs2000-cp 2-004f: revision - C1
[    2.426027] i2c-rcar e6510000.i2c: probed
[    2.430768] pca953x 4-0020: supply vcc not found, using dummy regulator
[    2.437469] pca953x 4-0020: using no AI
[    3.453889] i2c-rcar e66d8000.i2c: error -110 : 3
[    3.458601] pca953x 4-0020: failed writing register
[    3.463557] pca953x: probe of 4-0020 failed with error -110
[    5.501898] i2c-rcar e66d8000.i2c: error -110 : 2
[    7.517896] i2c-rcar e66d8000.i2c: error -110 : 2
[    9.533888] i2c-rcar e66d8000.i2c: error -110 : 2
[   11.549888] i2c-rcar e66d8000.i2c: error -110 : 2
[   13.565888] i2c-rcar e66d8000.i2c: error -110 : 2



TW8842 Switch
=============
          SW1 SW2 SW3 SW4 J8
cvbs      --- --- --- --- ---
mipirx    --- --- --- --- 3.3V
dtva8     --- --- --- --- GND
dtva16    --- --- ON  --- GND
dtva24    --- --- ON  ON  GND
dtvb8     --- --- --- --- ---
dtvb16    --- ON  --- --- ---
dtvb24    ON  ON  --- --- ---
lvdsrx1   --- ON  --- OFF ---
lvdsrx2   --- --- --- --- ---
DTVA&B 16 OFF ON  ON  OFF GND

=> Using  OFF ON  ON  OFF 3.3V





Current Combination
===================
afe
    ntsc    uyvy 1  fps=30
    pal     uyvy 1  fps=30
mipirx
    480p    uyvy 1/2  rgb 1/2/3
    720p    uyvy 1/2/4  rgb 2/3/4
    1080p   uyvy 1/2/4  rgb 2/3/4
dtva/dtvb
    480i    uyvy 1  fps=30
    576i    uyvy 1  fps=25
    480p    uyvy 1/2/4  rgb 1/2/3/4 fps=60
    576p    uyvy 1/2/4  rgb 1/2/3/4 fps=50
    720p    uyvy 1/2/4  rgb 2/3/4 fps=60
    1080p   uyvy 1/2/4  rgb 2/3/4 fps=60
lvdsrx1/lvdsrx2
    480p    rgb 1/2/3/4 fps=60
    576p    rgb 1/2/3/4 fps=50
    720p    rgb 2/3/4 fps=60
    1080p   rgb 2/3/4 fps=60





Dummy mode
==========
The dummy mode is for debugging. 
It is enabled when tw8842 driver can not read tw8842 I2C.
And, driver do not read/write tw8842 I2C.
The developer have to use TW-Dongle to update tw8842 I2C registers value.

Daughter Card (DC)
==================
Assign SIL9135 ID as 0x60 on DC_A.
Assign SIL9135 ID as 0x62 on DC_B.
If connect DTVA_MIPI connector and select 3.3V on J8,
    TC358748 that has 0x1C I2C ID, is enabled.

    ---------------------------------------------------
    #i2cdetect -r 4
    ...
         0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f
    00:          -- -- -- -- -- -- -- -- -- -- -- UU -- 
    10: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
    20: UU -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
    30: UU UU -- -- UU UU -- -- -- -- -- -- -- -- -- --
    40: -- -- -- -- UU -- -- -- -- -- -- -- -- -- -- -- 
    50: -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- 
    60: -- -- -- -- -- -- -- -- 68 -- UU -- -- -- -- -- 
    70: -- -- -- -- -- -- -- --                         
    ---------------------------------------------------
SIL9135 support only 100kHz I2C.
So, have to use i2c_smbus_~~~() functions.
And, the word data has LittleEndian order. 

7bit 8bit   description
0E  1C      TC358748
20  40      pca953x. I/O Expander. PCA9654EDTR2G
30  60      SIL9135        on DC_A
31  62      SIL9135 Packet on DC_A  
34  68      SIL9135        on DC_B
35  6A      SIL9135 Packet on DC_B
44  88      RAA278842
68  D0      9FGV0841AKILF
6A          Versaclock6 5P49V6901A. U61
---------------------------------------
70  E0 		ADV7482WBBCZ	VIDEO DECODER FOR MIPI CSI-2
CN29	EXIO Connector (MIPI CSI-2)
?? FE 	U58 MAX9611AUB+
?? F8	U59 MAX9611AUB+

I assume I2C is 3.3V. Yes, it is 3.3V.





----------------------------------------------------------
[    2.463344] In tw8842_probe
[    2.466202] tw8842_parse_dt vc:0 lane:4 cclock:0
[    2.470849] tw8842 4-0044: chip find @ 0x88 (e66d8000.i2c)
[    2.476881] Renesas tw8842 id:42 rev: 0 is found.
[    2.499690] DC_A SIL9135 smbus:0x30 Read 9135
[    2.503022] DC_B SIL9135 smbus:0x31 Read 9135
[    2.510479] dummy 4-000e: ReadTW8842_22: i2c send error, reg:0x0 ret:-6
[    2.521453] Err DC_A TC358748 smbus:0x0e
[    2.521459] tw8842_afe_init tw8842 4-0044 afe
[    2.531809] tw8842_dtva_init tw8842 4-0044 dtva
[    2.536811] tw8842_mipirx_init tw8842 4-0044 mipirx
[    2.541696] tw8842_dtvb_init tw8842 4-0044 dtvb
[    2.546696] tw8842_lvdsrx1_init tw8842 4-0044 lvdsrx1
[    2.551758] tw8842_lvdsrx2_init tw8842 4-0044 lvdsrx2
[    2.556817] tw8842_csi2_init tw8842 4-0044 tx
[    2.561179] Finish tw8842_probe
----------------------------------------------------------
[    2.406611] i2c /dev entries driver
[    2.421354] cs2000-cp 2-004f: revision - C1
[    2.425604] i2c-rcar e6510000.i2c: probed
[    2.430327] pca953x 4-0020: supply vcc not found, using dummy regulator
[    2.437038] pca953x 4-0020: using no AI
[    2.441726] gpio-355 (PCIE/SATA switch): hogged as output/low
[    2.453614] random: fast init done
[    2.457559] i2c-rcar e66d8000.i2c: probed
[    2.462895] In tw8842_probe
[    2.465743] tw8842_parse_dt vc:0 lane:4 cclock:0
[    2.470384] tw8842 4-0044: chip find @ 0x88 (e66d8000.i2c)
[    2.476408] Renesas tw8842 id:42 rev: 0 is found.
[    2.499211] DC_A SIL9135 smbus:0x30 Read 9135
[    2.502542] DC_B SIL9135 smbus:0x31 Read 9135
[    2.510173] DC_A TC358748 ID:0x31 Read 4401
[    2.520443] tw8842_afe_init tw8842 4-0044 afe
[    2.531059] tw8842_dtva_init tw8842 4-0044 dtva
[    2.536058] tw8842_mipirx_init tw8842 4-0044 mipirx
[    2.540944] tw8842_dtvb_init tw8842 4-0044 dtvb
[    2.545939] tw8842_lvdsrx1_init tw8842 4-0044 lvdsrx1
[    2.551000] tw8842_lvdsrx2_init tw8842 4-0044 lvdsrx2
[    2.556059] tw8842_csi2_init tw8842 4-0044 tx
[    2.560421] Finish tw8842_probe
[    2.567612] rcar-csi2 feaa0000.csi2: 4 lanes found
[    2.575487] rcar-vin e6ef0000.video: Entity type for entity tw8842 4-0044 tx was not initialized!
[    2.584378] tw8842 4-0044: Registered TX (tw8842 4-0044 tx)
[    2.589965] rcar-vin e6ef0000.video: Entity type for entity tw8842 4-0044 mipirx was not initialized!
[    2.599824] rcar-vin e6ef0000.video: Device registered as video0
[    2.605898] rcar-vin e6ef1000.video: Device registered as video1
[    2.611970] rcar-vin e6ef2000.video: Device registered as video2
[    2.618044] rcar-vin e6ef3000.video: Device registered as video3









TW-Dongle
=========
Do not connect TW-Dongle I2C when Salvator-XS uses I2C.
It has a multi-master issue.
To use I2C, Boot-up Salvator first, and then connect TW-Dognle I2C cable.

GStreamer Command
=================
vspfilter is broken on Yocto 3.21.0
Previous Command
    gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! \
        video/x-raw, format=$gst_input_format ! \
        queue ! vspfilter ! video/x-raw, format=BGRA ! waylandsink
New Command
    gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink
 or gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink



        
media topology
==============
On Yocto 3.21.0, /dev/video0 is changed from  "rcar_vin e6ef0000.video" to "VIN0 output".
type "media-ctl -p"


TC3587 Detection
================
TC3587 need REFCLK that comes from SIL9136. 
So, Download SIL9135 register first, and then check TC3587 ID.


DC_A DTVA
=========
It is broken on RAA278842 EVB 1.0.
Maybe Lanes between DC_A and DTVA routine is broken.
If connect DC_B YUV16 and DC_A YUV16,
    DTVB has Pink Video, and
    DTVA has Green Video.

Panel
=====
Driver support 1080P Panel.
Connect panel at CN6.

TW8842 Topology
===============
           +----------------+               +----------------+
            |tw8842 4-0044   |               |                |
 CVBS1-->(0)|afe             |(2)-------->(0)|                |                   
 CVBS2-->(1)|/dev/v4l-subdev1|               |tw8842 4-0044   |          
            +----------------+               |tx              |(6)===>
            +----------------+               |/dev/v4l-subdev7|  2Lane   
 HDMI       |tw8842 4-0044   |               |                |  Max:4   
 Dongle+>(0)|mipirx          |(1)-------->(1)|                |
 (A)   |    |/dev/v4l-subdev2|               |                |
       |    +----------------+               |                |
       |    +----------------+               |                |
       |    |tw8842 4-0044   |               |                | 
       +>(0)|dtva            |(1)-------->(2)|                |
            |/dev/v4l-subdev3|               |                |
            +----------------+               |                | 
            +----------------+               |                |
 HDMI       |tw8842 4-0044   |               |                |
 Dongle+>(0)|dtvb            |(1)-------->(3)|(default)       |
 (B)   |    |/dev/v4l-subdev4|   (default)   |                |
       |    +----------------+               |                |
       |    +----------------+               |                |
       |    |tw8842 4-0044   |               |                |
       +>(0)|lvdsrx1         |(1)-------->(4)|                |
       |    |/dev/v4l-subdev5|               |                |
       |    +----------------+               |                |
       |    +----------------+               |                |
       |    |tw8842 4-0044   |               |                |
       +>(0)|lvdsrx2         |(1)-------->(5)|                |
            |/dev/v4l-subdev6|               |                |
            +----------------+               +----------------+


        +----------------+           +--------------+
        |rcar_csi2       |(1)---->(0)|rcar_vin      |
===> (0)|feaa0000.csi2   |(2)--x     |e6ef0000.video|
        |/dev/v4l-subdev0|(3)--x     |/dev/video0   |
        +----------------+(4)--x     +--------------+


The default
===========
4 Lanes
DTVB; Pad 3 on "tw8842 4-0044 tx"
UYVY(1X16)
720P


Errata
======
Issue: Gstreamr video is shaking on 720P
Reason: It has a dropping
Duplicate
    dmesg -c
    gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink
    dmesg -c
    -------------
    [  546.012902] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.012910] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.012914] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.012923] rcar-vin e6ef0000.video: Pre-Clip: 1280x720@0:0 Post-Clip: 1280x720@0:0
    [  546.012928] rcar-vin e6ef0000.video: Capture on in continuous mode
    [  546.063576] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.080238] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.096948] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.113599] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.130307] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.146965] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.163672] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.180333] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.197040] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.213699] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.230408] rcar-vin e6ef0000.video: Dropping frame 10
    [  546.230413] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.247066] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.263775] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.280433] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.297140] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.313801] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.330507] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.347167] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.363876] rcar-vin e6ef0000.video: Dropping frame 18
    [  546.363881] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.380618] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.397244] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.413902] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.430608] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.447270] rcar-vin e6ef0000.video: Filling HW slot: 2
    [  546.463976] rcar-vin e6ef0000.video: Filling HW slot: 0
    [  546.480637] rcar-vin e6ef0000.video: Filling HW slot: 1
    [  546.497343] rcar-vin e6ef0000.video: Dropping frame 26
    -----------------------
Use rcar-capture application program
    systemctl stop weston
    dmesg -c
    rcar-capture
    dmesg -c
    
    for 1080P, use
    ./rcar-capture -s 1920x1080

             
Issue: Pink video on DTV_B and Green video on DTV_A.
Reason: 
    Maybe, DTVA video path issue.


Issue: Forgy Video on DTVA RGB
Reason:
    I assume, the video path between SIL9135 to TW8842 has a problem
    


tw8842.py
=========
This python program can generate the commands, and execute.
parameters
  input=[afe|mipirx|dtva|dtvb|lvdsrx1|lvdsrx2] default=dtvb
  video=[480i|480p|567i|576p|720p|1080p] default=720p.
  video=[ntsc|pal] on AFE. it can skip pixel,fps,lane
  pixel=[rgb|uyvy] default=uyvy
  fps=[1/60|1/30|100/5994|60|59.94] default=1/60
  lane=[1|2|3|4] default=2
  -DEBUG  enable dmesg -c
  -EXE execute commands. else, print commands



BK200128
=========
add rx->s_dv_timings
method1
    v4l2-ctl -d /dev/v4l-subdev1 --set-subdev-fps pad=2,fps=60
method2
    media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
    media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
method3
    The index 1 means, 720P60, so it will assign @1/60.
    v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=1
    media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"
    The index 4 means, 720P59.94, so it will assign @100/5994.
    v4l2-ctl -d /dev/v4l-subdev1 --set-dv-bt-timings index=4
    media-ctl -V "'raa279972 4-003d AHL':2 [fmt:UYVY8_1X16/1280x720 field:none]"


--query-dv-timings      VIDIOC_QUERY_DV_TIMINGS
--get-dv-timings        VIDIOC_G_DV_TIMINGS

--list-dv-timings       VIDIOC_ENUM_DV_TIMINGS
--set-dv-bt-timings     VIDIOC_S_DV_TIMINGS



root@salvator-x:~# media-ctl -p
=======================================================================

Media controller API version 4.14.75

Media device information
------------------------
driver          rcar_vin
model           renesas,vin-r8a7795
serial          
bus info        platform:e6ef0000.video
hw revision     0x0
driver version  4.14.75

Device topology
- entity 1: rcar_csi2 feaa0000.csi2 (5 pads, 9 links)
            type V4L2 subdev subtype Unknown flags 0
            device node name /dev/v4l-subdev0
        pad0: Sink
                [fmt:unknown/0x0]
                <- "tw8842 4-0044 tx":6 [ENABLED,IMMUTABLE]
        pad1: Source
                [fmt:unknown/0x0]
                -> "VIN0 output":0 [ENABLED]
                -> "VIN1 output":0 []
                -> "VIN2 output":0 []
        pad2: Source
                [fmt:unknown/0x0]
                -> "VIN0 output":0 []
                -> "VIN1 output":0 []
                -> "VIN3 output":0 [ENABLED]
        pad3: Source
                [fmt:unknown/0x0]
                -> "VIN2 output":0 []
        pad4: Source
                [fmt:unknown/0x0]
                -> "VIN3 output":0 []

- entity 7: tw8842 4-0044 tx (7 pads, 7 links)
            type V4L2 subdev subtype Unknown flags 0
            device node name /dev/v4l-subdev7
        pad0: Sink
                <- "tw8842 4-0044 afe":2 [0x8]
        pad1: Sink
                <- "tw8842 4-0044 mipirx":1 [0x8]
        pad2: Sink
                <- "tw8842 4-0044 dtva":1 [0x8]
        pad3: Sink
                <- "tw8842 4-0044 dtvb":1 [ENABLED,0x8]
        pad4: Sink
                <- "tw8842 4-0044 lvdsrx1":1 [0x8]
        pad5: Sink
                <- "tw8842 4-0044 lvdsrx2":1 [0x8]
        pad6: Source
                [fmt:unknown/0x0]
                -> "rcar_csi2 feaa0000.csi2":0 [ENABLED,IMMUTABLE]

- entity 15: tw8842 4-0044 afe (3 pads, 1 link)
             type V4L2 subdev subtype Decoder flags 0
             device node name /dev/v4l-subdev1
        pad0: Sink
        pad1: Sink
        pad2: Source
                [fmt:UYVY8_2X8/720x480 field:interlaced colorspace:smpte170m]
                -> "tw8842 4-0044 tx":0 [0x8]

- entity 21: tw8842 4-0044 mipirx (2 pads, 1 link)
             type V4L2 subdev subtype Unknown flags 0
             device node name /dev/v4l-subdev2
        pad0: Sink
                [fmt:unknown/0x0@1/60]
                [dv.caps:BT.656/1120 
                    min:640x480@13000000 max:1920x1200@162000000 
                    stds:CEA-861,DMT caps:progressive]
        pad1: Source
                [fmt:UYVY8_1X16/1280x720@1/60 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 
                    min:640x480@13000000 max:1920x1200@162000000 
                    stds:CEA-861,DMT caps:progressive]
                [dv.query:no-link]
                [dv.current:BT.656/1120 1280x720p60 (1650x750) 
                    stds:CEA-861 flags:can-reduce-fps,CE-video,has-cea861-vic]
                -> "tw8842 4-0044 tx":1 [0x8]

- entity 26: tw8842 4-0044 dtva (2 pads, 1 link)
             type V4L2 subdev subtype Unknown flags 0
             device node name /dev/v4l-subdev3
        pad0: Sink
                [fmt:unknown/0x0@1/60]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
        pad1: Source
                [fmt:UYVY8_1X16/1280x720@1/60 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
                [dv.query:no-link]
                [dv.current:BT.656/1120 1280x720p60 (1650x750) 
                stds:CEA-861 flags:can-reduce-fps,CE-video,has-cea861-vic]
                -> "tw8842 4-0044 tx":2 [0x8]

- entity 31: tw8842 4-0044 dtvb (2 pads, 1 link)
             type V4L2 subdev subtype Unknown flags 0
             device node name /dev/v4l-subdev4
        pad0: Sink
                [fmt:UYVY8_1X16/1280x720@1/60 field:none]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
        pad1: Source
                [fmt:UYVY8_1X16/1280x720@1/60 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
                [dv.detect:BT.656/1120 6x5p0 (104x0) stds: flags:]
                [dv.current:BT.656/1120 1280x720p60 (1650x750) 
                stds:CEA-861 flags:can-reduce-fps,CE-video,has-cea861-vic]
                -> "tw8842 4-0044 tx":3 [ENABLED,0x8]

- entity 36: tw8842 4-0044 lvdsrx1 (2 pads, 1 link)
             type V4L2 subdev subtype Unknown flags 0
             device node name /dev/v4l-subdev5
        pad0: Sink
                [fmt:unknown/0x0]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
        pad1: Source
                [fmt:RGB888_1X24/1280x720 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
                [dv.query:no-link]
                [dv.current:BT.656/1120 1280x720p60 (1650x750) 
                stds:CEA-861 flags:can-reduce-fps,CE-video,has-cea861-vic]
                -> "tw8842 4-0044 tx":4 [0x8]

- entity 41: tw8842 4-0044 lvdsrx2 (2 pads, 1 link)
             type V4L2 subdev subtype Unknown flags 0
             device node name /dev/v4l-subdev6
        pad0: Sink
                [fmt:unknown/0x0]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
        pad1: Source
                [fmt:RGB888_1X24/1280x720 field:none colorspace:rec709]
                [dv.caps:BT.656/1120 
                min:640x480@13000000 max:1920x1200@162000000 
                stds:CEA-861,DMT caps:progressive]
                [dv.query:no-link]
                [dv.current:BT.656/1120 1280x720p60 (1650x750) 
                stds:CEA-861 flags:can-reduce-fps,CE-video,has-cea861-vic]
                -> "tw8842 4-0044 tx":5 [0x8]

- entity 64: VIN0 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video0
        pad0: Sink
                <- "rcar_csi2 feaa0000.csi2":1 [ENABLED]
                <- "rcar_csi2 feaa0000.csi2":2 []

- entity 68: VIN1 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video1
        pad0: Sink
                <- "rcar_csi2 feaa0000.csi2":2 []
                <- "rcar_csi2 feaa0000.csi2":1 []

- entity 72: VIN2 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video2
        pad0: Sink
                <- "rcar_csi2 feaa0000.csi2":1 []
                <- "rcar_csi2 feaa0000.csi2":3 []

- entity 76: VIN3 output (1 pad, 2 links)
             type Node subtype V4L flags 0
             device node name /dev/video3
        pad0: Sink
                <- "rcar_csi2 feaa0000.csi2":2 [ENABLED]
                <- "rcar_csi2 feaa0000.csi2":4 []

- entity 80: VIN4 output (1 pad, 0 link)
             type Node subtype V4L flags 0
             device node name /dev/video4
        pad0: Sink

- entity 84: VIN5 output (1 pad, 0 link)
             type Node subtype V4L flags 0
             device node name /dev/video5
        pad0: Sink

- entity 88: VIN6 output (1 pad, 0 link)
             type Node subtype V4L flags 0
             device node name /dev/video6
        pad0: Sink

- entity 92: VIN7 output (1 pad, 0 link)
             type Node subtype V4L flags 0
             device node name /dev/video7
        pad0: Sink

root@salvator-x:~#
root@salvator-x:~#

CSI2 max speed
===============
H3/V3H CSI2 max speed 1.5Gbps
TW8842 CSI2 max speed 1.2Gbps

                PCLK   UYVY    RGB 
720P60 1lane    74.25 1188MHz 1782MHz
       2lane                   891MHz

                PCLK   UYVY    RGB 
1080P60 1lane  148.5 2376MHz 3564MHz
        2lane        1188    1782MHz
        3lane                1188

720P30  1lane  37.125 594MHz  891MHz

1080P30 1lane    74.25 1188MHz 1782MHz
        2lane                  891MHz


Commands
========

=====================================================================
./tw8842.py input=afe video=ntsc -EXE OK
./tw8842.py input=afe video=pal -EXE OK
=====================================================================
./tw8842.py input=mipirx video=720p pixel=uyvy fps=60 lane=4 -EXE OK
./tw8842.py input=mipirx video=720p pixel=uyvy fps=60 lane=2 -EXE OK
./tw8842.py input=mipirx video=720p pixel=uyvy fps=60 lane=1 -EXE OK
./tw8842.py input=mipirx video=720p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=mipirx video=720p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=mipirx video=720p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=mipirx video=720p pixel=rgb fps=60 lane=1 -EXE Not Support

./tw8842.py input=mipirx video=1080p pixel=uyvy fps=60 lane=4 -EXE OK
./tw8842.py input=mipirx video=1080p pixel=uyvy fps=60 lane=2 -EXE OK
./tw8842.py input=mipirx video=1080p pixel=uyvy fps=60 lane=1 -EXE Not Support
./tw8842.py input=mipirx video=1080p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=mipirx video=1080p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=mipirx video=1080p pixel=rgb fps=60 lane=2 -EXE Not Support
./tw8842.py input=mipirx video=1080p pixel=rgb fps=60 lane=1 -EXE Not Support

./tw8842.py input=mipirx video=480p pixel=yuv fps=60 lane=4 -EXE Not Support
./tw8842.py input=mipirx video=480p pixel=yuv fps=60 lane=2 -EXE OK
./tw8842.py input=mipirx video=480p pixel=yuv fps=60 lane=1 -EXE OK
./tw8842.py input=mipirx video=480p pixel=rgb fps=60 lane=4 -EXE Not Support
./tw8842.py input=mipirx video=480p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=mipirx video=480p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=mipirx video=480p pixel=rgb fps=60 lane=1 -EXE OK

=====================================================================
./tw8842.py input=dtva video=720p pixel=uyvy fps=30 lane=4 -EXE OK
./tw8842.py input=dtva video=720p pixel=uyvy fps=30 lane=2 -EXE OK
./tw8842.py input=dtva video=720p pixel=uyvy fps=30 lane=1 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=30 lane=4 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=30 lane=3 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=30 lane=2 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=30 lane=1 -EXE OK

./tw8842.py input=dtva video=1080p pixel=uyvy fps=30 lane=4 -EXE OK
./tw8842.py input=dtva video=1080p pixel=uyvy fps=30 lane=2 -EXE OK
./tw8842.py input=dtva video=1080p pixel=uyvy fps=30 lane=1 -EXE OK
./tw8842.py input=dtva video=1080p pixel=rgb fps=30 lane=4 -EXE OK
./tw8842.py input=dtva video=1080p pixel=rgb fps=30 lane=3 -EXE OK
./tw8842.py input=dtva video=1080p pixel=rgb fps=30 lane=2 -EXE OK

./tw8842.py input=dtva video=720p pixel=uyvy fps=60 lane=4 -EXE OK
./tw8842.py input=dtva video=720p pixel=uyvy fps=60 lane=2 -EXE OK
./tw8842.py input=dtva video=720p pixel=uyvy fps=60 lane=1 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=dtva video=720p pixel=rgb fps=60 lane=1 -EXE Not Support

./tw8842.py input=dtva video=1080p pixel=uyvy fps=60 lane=4 -EXE OK
./tw8842.py input=dtva video=1080p pixel=uyvy fps=60 lane=2 -EXE OK
./tw8842.py input=dtva video=1080p pixel=uyvy fps=60 lane=1 -EXE Not Support
./tw8842.py input=dtva video=1080p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=dtva video=1080p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=dtva video=1080p pixel=rgb fps=60 lane=2 -EXE Not Support
./tw8842.py input=dtva video=1080p pixel=rgb fps=60 lane=1 -EXE Not Support

./tw8842.py input=dtva video=480p pixel=yuv fps=60 lane=4 -EXE OK
./tw8842.py input=dtva video=480p pixel=yuv fps=60 lane=2 -EXE OK
./tw8842.py input=dtva video=480p pixel=yuv fps=60 lane=1 -EXE OK
./tw8842.py input=dtva video=480p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=dtva video=480p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=dtva video=480p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=dtva video=480p pixel=rgb fps=60 lane=1 -EXE OK

./tw8842.py input=dtva video=576p pixel=yuv fps=50 lane=4 -EXE OK
./tw8842.py input=dtva video=576p pixel=yuv fps=50 lane=2 -EXE OK
./tw8842.py input=dtva video=576p pixel=yuv fps=50 lane=1 -EXE OK
./tw8842.py input=dtva video=576p pixel=rgb fps=50 lane=4 -EXE OK
./tw8842.py input=dtva video=576p pixel=rgb fps=50 lane=3 -EXE OK
./tw8842.py input=dtva video=576p pixel=rgb fps=50 lane=2 -EXE OK
./tw8842.py input=dtva video=576p pixel=rgb fps=50 lane=1 -EXE OK

./tw8842.py input=dtva video=480i pixel=yuv fps=30 lane=1 -EXE OK
./tw8842.py input=dtva video=576i pixel=yuv fps=25 lane=1 -EXE OK

=====================================================================
./tw8842.py input=dtvb video=720p pixel=uyvy fps=60 lane=4 -EXE OK
./tw8842.py input=dtvb video=720p pixel=uyvy fps=60 lane=2 -EXE OK
./tw8842.py input=dtvb video=720p pixel=uyvy fps=60 lane=1 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=60 lane=1 -EXE Not Support

./tw8842.py input=dtvb video=1080p pixel=uyvy fps=60 lane=4 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=uyvy fps=60 lane=2 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=uyvy fps=60 lane=1 -EXE Not Support
./tw8842.py input=dtvb video=1080p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=rgb fps=60 lane=2 -EXE Not Support
./tw8842.py input=dtvb video=1080p pixel=rgb fps=60 lane=1 -EXE Not Support

./tw8842.py input=dtvb video=480p pixel=yuv fps=60 lane=4 -EXE OK
./tw8842.py input=dtvb video=480p pixel=yuv fps=60 lane=2 -EXE OK
./tw8842.py input=dtvb video=480p pixel=yuv fps=60 lane=1 -EXE OK
./tw8842.py input=dtvb video=480p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=dtvb video=480p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=dtvb video=480p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=dtvb video=480p pixel=rgb fps=60 lane=1 -EXE OK

./tw8842.py input=dtvb video=576p pixel=yuv fps=50 lane=4 -EXE OK
./tw8842.py input=dtvb video=576p pixel=yuv fps=50 lane=2 -EXE OK
./tw8842.py input=dtvb video=576p pixel=yuv fps=50 lane=1 -EXE OK
./tw8842.py input=dtvb video=576p pixel=rgb fps=50 lane=4 -EXE OK
./tw8842.py input=dtvb video=576p pixel=rgb fps=50 lane=3 -EXE OK
./tw8842.py input=dtvb video=576p pixel=rgb fps=50 lane=2 -EXE OK
./tw8842.py input=dtvb video=576p pixel=rgb fps=50 lane=1 -EXE OK

./tw8842.py input=dtvb video=480i pixel=yuv fps=30 lane=1 -EXE OK
./tw8842.py input=dtvb video=576i pixel=yuv fps=25 lane=1 -EXE OK

./tw8842.py input=dtvb video=720p pixel=uyvy fps=30 lane=4 -EXE OK
./tw8842.py input=dtvb video=720p pixel=uyvy fps=30 lane=2 -EXE OK
./tw8842.py input=dtvb video=720p pixel=uyvy fps=30 lane=1 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=30 lane=4 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=30 lane=3 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=30 lane=2 -EXE OK
./tw8842.py input=dtvb video=720p pixel=rgb fps=30 lane=1 -EXE OK

./tw8842.py input=dtvb video=1080p pixel=uyvy fps=30 lane=4 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=uyvy fps=30 lane=2 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=uyvy fps=30 lane=1 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=rgb fps=30 lane=4 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=rgb fps=30 lane=3 -EXE OK
./tw8842.py input=dtvb video=1080p pixel=rgb fps=30 lane=2 -EXE OK


=====================================================================
./tw8842.py input=lvdsrx1 video=480p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=lvdsrx1 video=480p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=lvdsrx1 video=480p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=lvdsrx1 video=480p pixel=rgb fps=60 lane=1 -EXE OK

./tw8842.py input=lvdsrx1 video=576p pixel=rgb fps=50 lane=4 -EXE OK
./tw8842.py input=lvdsrx1 video=576p pixel=rgb fps=50 lane=3 -EXE OK
./tw8842.py input=lvdsrx1 video=576p pixel=rgb fps=50 lane=2 -EXE OK
./tw8842.py input=lvdsrx1 video=576p pixel=rgb fps=50 lane=1 -EXE OK

./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=60 lane=2 -EXE OK

./tw8842.py input=lvdsrx1 video=1080p pixel=rgb fps=60 lane=4 -EXE Not Support.
./tw8842.py input=lvdsrx1 video=1080p pixel=rgb fps=60 lane=3 -EXE Not Support.

./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=30 lane=4 -EXE Not Support.
./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=30 lane=3 -EXE Not Support.
./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=30 lane=2 -EXE Not Support.
./tw8842.py input=lvdsrx1 video=720p pixel=rgb fps=30 lane=1 -EXE Not Support.

./tw8842.py input=lvdsrx1 video=1080p pixel=rgb fps=30 lane=4 -EXE Not Support.
./tw8842.py input=lvdsrx1 video=1080p pixel=rgb fps=30 lane=3 -EXE Not Support.
./tw8842.py input=lvdsrx1 video=1080p pixel=rgb fps=30 lane=2 -EXE Not Support.
=====================================================================
./tw8842.py input=lvdsrx2 video=480p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=lvdsrx2 video=480p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=lvdsrx2 video=480p pixel=rgb fps=60 lane=2 -EXE OK
./tw8842.py input=lvdsrx2 video=480p pixel=rgb fps=60 lane=1 -EXE OK

./tw8842.py input=lvdsrx2 video=576p pixel=rgb fps=50 lane=4 -EXE OK
./tw8842.py input=lvdsrx2 video=576p pixel=rgb fps=50 lane=3 -EXE OK
./tw8842.py input=lvdsrx2 video=576p pixel=rgb fps=50 lane=2 -EXE OK
./tw8842.py input=lvdsrx2 video=576p pixel=rgb fps=50 lane=1 -EXE OK

./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=60 lane=3 -EXE OK
./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=60 lane=2 -EXE OK

./tw8842.py input=lvdsrx2 video=1080p pixel=rgb fps=60 lane=4 -EXE OK
./tw8842.py input=lvdsrx2 video=1080p pixel=rgb fps=60 lane=3 -EXE OK


./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=30 lane=4 -EXE Not Support.
./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=30 lane=3 -EXE Not Support.
./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=30 lane=2 -EXE Not Support.
./tw8842.py input=lvdsrx2 video=720p pixel=rgb fps=30 lane=1 -EXE Not Support.

./tw8842.py input=lvdsrx2 video=1080p pixel=rgb fps=30 lane=4 -EXE Not Support.
./tw8842.py input=lvdsrx2 video=1080p pixel=rgb fps=30 lane=3 -EXE Not Support.
./tw8842.py input=lvdsrx2 video=1080p pixel=rgb fps=30 lane=2 -EXE Not Support.




=================================================================
Example VirtualChannel_1, 2Lane.
VC1_2Lane 0x23. It is 35 on decimal.
dmesg -c
media-ctl -r
media-ctl -l "'rcar_csi2 feaa0000.csi2':2-> 'VIN1 output':0 [1]"
media-ctl -l "'tw8842 4-0044 mipirx':1-> 'tw8842 4-0044 tx':1 [9]"
v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '1 -> 6 [1]'
v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '1 -> 6 [1]'
v4l2-ctl -d  /dev/v4l-subdev7 --g-routing
dmesg -c
v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '4 35'
v4l2-ctl -d  /dev/v4l-subdev7 --s-mbus '4 35'

media-ctl --get-v4l2 "'tw8842 4-0044 mipirx':0"
media-ctl -V "'tw8842 4-0044 mipirx':0 [fmt:UYVY8_1X16/1280x720 field:none]"
media-ctl --get-v4l2 "'tw8842 4-0044 mipirx':0"
dmesg -c

v4l2-ctl -d /dev/v4l-subdev2 --set-subdev-fps pad=1,fps=60
media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none]"
dmesg -c


media-ctl -V "'tw8842 4-0044 tx':6 [fmt:UYVY8_1X16/1280x720 field:none]"
media-ctl -V "'rcar_csi2 feaa0000.csi2':1 [fmt:UYVY8_1X16/1280x720 field:none]"
dmesg -c

gst-launch-1.0 v4l2src device=/dev/video1 io-mode=dmabuf ! waylandsink
========================================================================> Working


Modified Files
==============
Kernel
    arch/arm64/boot/dts/renesas
        Makefile
            dtb-$(CONFIG_ARCH_R8A7795) += r8a7795-salvator-xs-isl79972.dtb
            dtb-$(CONFIG_ARCH_R8A7795) += r8a7795-salvator-xs-raa279972.dtb
            dtb-$(CONFIG_ARCH_R8A7795) += r8a7795-salvator-xs-tw8842.dtb
            dtb-$(CONFIG_ARCH_R8A7795) += r8a7795-salvator-xs-tw9992.dtb
            dtb-$(CONFIG_ARCH_R8A7795) += r8a7795-salvator-xs-isl79987.dtb
            #BKTODO
            #dtb-$(CONFIG_ARCH_R8A7795) += r8a7795-salvator-xs-tw8846.dtb
            # AHL board 
            dtb-$(CONFIG_ARCH_R8A77980) += r8a77980-v3hsk-ahl.dtb
            dtb-$(CONFIG_ARCH_R8A77980) += r8a77980-v3hsk-ahl2.dtb
        r8a7795-salvator-xs-isl79972.dts
        r8a7795-salvator-xs-isl79987.dts
        r8a7795-salvator-xs-raa279972.dts
        r8a7795-salvator-xs-tw8842.dts
        r8a7795-salvator-xs-tw9992.dts
        r8a7795.dtsi
            BK190128 HDMI first
    arch/arm64/configs
        isl79972-191010.config
        isl79987-191205.config
        raa279972-191114.config
        raa279972-soc-191015.config
        tw8842-191011.config
        tw8842-200224.config
        tw9992-191118.config
    drivers/media/i2c/soc_camera
        Kconfig
        Makefile
        isl79972-hdmi.c
        isl79972-soc.c
        isl79972-soc.h
        raa279971-soc.c
        raa279972-soc.c
        raa279972-soc.h
    drivers/media/i2c/tw8842
        Makefile
        tw8842-core.c
        tw8842-csi2.c
        tw8842-dtv.c
        tw8842-afe.c
        tw8842.h
        tw8842_reg.h.c
        tw8842_dc_a_reg.h
        tw8842.py
    drivers/media/i2c/tw8846
        Makefile
        tw8846-afe.c
        tw8846-core.c
        tw8846-csi2.c
        tw8846-dtv.v
        tw8846.h        
    drivers/media/i2c/
        Kconfig
        Makefile
        isl79972.c
        isl79972_reg.h
        isl79987.c
        raa279972.c
        raa279972_reg.h
        tw9992.c
    drivers/media/platform/rcar-vin
        rcar-csi2.c
        rcar-dma.c
        rcar-v4l2.c
    drivers/media/platform/soc_camera
        rcar_csi2.c
        rcar_isp.c
        rcar_vin.c
    drivers/media/v4l2-core
        Kconfig
        v4l2-async.c
        v4l2-dev.c
        v4l2-ioctl.c
        v4l2-subdev.c
    drivers/media
        media-entity.c

    include/media
        v4l2-ioctl.h
        v4l2-subdev.h
    include/uapi/linux
        media.h
        v4l2-subdev.h
                        

$WORK/meta-renesas/meta-rcar-gen3/conf/machine/salvator-x.conf
KERNEL_DEVICETREE_r8a7795 = " \
    renesas/r8a7795-es1-salvator-x.dtb \
    renesas/r8a7795-salvator-x.dtb \
    renesas/r8a7795-salvator-xs.dtb \
    renesas/r8a7795-salvator-xs-2x2g.dtb \
    renesas/r8a7795-salvator-xs-4x2g.dtb \
	renesas/r8a7795-salvator-xs-isl79972.dtb \
	renesas/r8a7795-salvator-xs-raa279972.dtb \
	renesas/r8a7795-salvator-xs-tw8842.dtb \
	renesas/r8a7795-salvator-xs-tw9992.dtb \
	renesas/r8a7795-salvator-xs-isl79987.dtb \
"
#BKTODO
#	renesas/r8a7795-salvator-xs-tw8846.dtb                                         
















       
       
