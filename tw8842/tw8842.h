#include <linux/i2c.h>

#ifndef _TW8842_H_
#define _TW8842_H_


#define tw_err(a, fmt, arg...)	dev_err(a->dev, fmt, ##arg)
#define tw_info(a, fmt, arg...) dev_info(a->dev, fmt, ##arg)
#define tw_dbg(a, fmt, arg...)	dev_dbg(a->dev, fmt, ##arg)


/**
 * TW8842 Topology
 * ===============
           +----------------+                +----------------+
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

*/


/* I2C slave addresses */
#define TW8842_I2C_IO   0x44
#define TW8842_CHIP_ID  0x42

#define DAUGHTER_CARD_A    0
#define DAUGHTER_CARD_B    1

struct tw8842_meas {
    u16 hPeriod;
    u16 hStart;     /*R530[]R531[] */
    u16 hWidth;     /*R534[]R537[] - hStart + 1 */ 
    u16 hSync;      /*R526[]R527[] if ActiveHigh */
    
    u16 vPeriod;    /*R522[]R523[] */
    u16 vStart;     /*R538[]R539[] */
    u16 vHeight;    /*R53C[]R53D[] - vStart + 1 */
    u16 vSync;      /*R52A[]R52B[] if ActiveHigh */
    u32 vFreq;      /*= 27000000 / R545[]R546[]R547[] if R509[7]==1 */ 
    
    u8 valid; 
};

enum tw8842_ports {
	TW8842_PORT_AIN0 = 0,
	TW8842_PORT_AIN1 = 1,
	TW8842_PORT_MIPIRX = 2, 
	TW8842_PORT_DTVA = 3, 
	TW8842_PORT_DTVB = 4, 
	TW8842_PORT_LVDS1 = 5, 
	TW8842_PORT_LVDS2 = 6, 
	TW8842_PORT_CSI2 = 7,	/* output: MIPI_TX */
	TW8842_PORT_MAX = 8,
};
enum tw8842_csi2_pads {
	TW8842_CSI2_AFE_SINK,
	TW8842_CSI2_MIPIRX_SINK, 
	TW8842_CSI2_DTVA_SINK, 
	TW8842_CSI2_DTVB_SINK, 		/* <--default sink */
	TW8842_CSI2_LVDSRX1_SINK, 
	TW8842_CSI2_LVDSRX2_SINK, 
	TW8842_CSI2_SOURCE,
	TW8842_CSI2_NR_PADS,
};
struct tw8842_csi2 {
	struct tw8842_state *state;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
    struct v4l2_subdev_frame_interval fi;
    int double_clocked;
    struct tw8842_meas meas;

	struct media_pad pads[TW8842_CSI2_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;

	unsigned int lane;
	unsigned int vc_ch;
	unsigned int continous_clock;

	unsigned int input;
};
#define notifier_to_csi2(n) container_of(n, struct tw8842_csi2, notifier)
#define tw8842_sd_to_csi2(sd) container_of(sd, struct tw8842_csi2, sd)
#define TW8842_CSI2_MAX_SUBDEVS 1

enum tw8842_afe_pads {
	TW8842_AFE_AIN0_SINK,
	TW8842_AFE_AIN1_SINK,
	TW8842_AFE_CSI2_SOURCE,
	TW8842_AFE_NR_PADS,
};
struct tw8842_afe {
	struct media_pad pads[TW8842_AFE_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
	struct v4l2_subdev_frame_interval fi;
    int double_clocked;
    int s_dv_timings;
    
	bool streaming;
	v4l2_std_id curr_norm;		/* standard */
	unsigned int csi2_input;	/* AIN0 or AIN1 */ 
};
#define tw8842_ctrl_to_afe(ctrl) \
	container_of(ctrl->handler, struct tw8842_afe, ctrl_hdl)
#define tw8842_sd_to_afe(sd) container_of(sd, struct tw8842_afe, sd)


enum tw8842_mipirx_pads {
	TW8842_MIPIRX_SINK,
	TW8842_MIPIRX_CSI2_SOURCE, 
	TW8842_MIPIRX_NR_PADS,
};
struct tw8842_mipirx {
	struct media_pad pads[TW8842_MIPIRX_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
	struct v4l2_subdev_frame_interval fi;	
	struct v4l2_fract aspect_ratio;
	int double_clocked;
	struct tw8842_meas meas;
	int s_dv_timings;
	bool streaming;
};
#define tw8842_ctrl_to_mipirx(ctrl) \
	container_of(ctrl->handler, struct tw8842_mipirx, ctrl_hdl)
#define tw8842_sd_to_mipirx(sd) container_of(sd, struct tw8842_mipirx, sd)


enum tw8842_dtva_pads { 
	TW8842_DTVA_SINK,
	TW8842_DTVA_CSI2_SOURCE, 
	TW8842_DTVA_NR_PADS,
};
struct tw8842_dtva {
	struct media_pad pads[TW8842_DTVA_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
	struct v4l2_subdev_frame_interval fi;	
	struct v4l2_fract aspect_ratio;
	int double_clocked;
	struct tw8842_meas meas;
	int s_dv_timings;
	bool streaming;
};
#define tw8842_ctrl_to_dtva(ctrl) \
	container_of(ctrl->handler, struct tw8842_dtva, ctrl_hdl)
#define tw8842_sd_to_dtva(sd) container_of(sd, struct tw8842_dtva, sd)


enum tw8842_dtvb_pads {
	TW8842_DTVB_SINK,
	TW8842_DTVB_CSI2_SOURCE, 
	TW8842_DTVB_NR_PADS,
};
struct tw8842_dtvb {
	struct media_pad pads[TW8842_DTVB_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
	struct v4l2_subdev_frame_interval fi;	
	struct v4l2_fract aspect_ratio;
	int double_clocked;
	struct tw8842_meas meas;
	int s_dv_timings;
	bool streaming;
};
#define tw8842_ctrl_to_dtvb(ctrl) \
	container_of(ctrl->handler, struct tw8842_dtvb, ctrl_hdl)
#define tw8842_sd_to_dtvb(sd) container_of(sd, struct tw8842_dtvb, sd)

enum tw8842_lvdsrx1_pads { 
	TW8842_LVDSRX1_SINK,
	TW8842_LVDSRX1_CSI2_SOURCE, 
	TW8842_LVDSRX1_NR_PADS,
};
struct tw8842_lvdsrx1 {
	struct media_pad pads[TW8842_LVDSRX1_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
	struct v4l2_subdev_frame_interval fi;	
	struct v4l2_fract aspect_ratio;
	int double_clocked;
	struct tw8842_meas meas;
	int s_dv_timings;
	bool streaming;
};
#define tw8842_ctrl_to_lvdsrx1(ctrl) \
	container_of(ctrl->handler, struct tw8842_lvdsrx1, ctrl_hdl)
#define tw8842_sd_to_lvdsrx1(sd) container_of(sd, struct tw8842_lvdsrx1, sd)

enum tw8842_lvdsrx2_pads { 
	TW8842_LVDSRX2_SINK,
	TW8842_LVDSRX2_CSI2_SOURCE, 
	TW8842_LVDSRX2_NR_PADS,
};
struct tw8842_lvdsrx2 {
	struct media_pad pads[TW8842_LVDSRX2_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;
	struct v4l2_subdev_frame_interval fi;	
	struct v4l2_fract aspect_ratio;
	int double_clocked;
	struct tw8842_meas meas;
	int s_dv_timings;
	bool streaming;
};
#define tw8842_ctrl_to_lvdsrx2(ctrl) \
	container_of(ctrl->handler, struct tw8842_lvdsrx2, ctrl_hdl)
#define tw8842_sd_to_lvdsrx2(sd) container_of(sd, struct tw8842_lvdsrx2, sd)

/* 1080P Panel */
struct tw8842_panel {
    struct v4l2_mbus_framefmt format;
};

struct tw8842_state {
	struct device *dev;
	struct i2c_client *client;
	struct mutex mutex;

	struct device_node *endpoints[TW8842_PORT_MAX];

    struct i2c_client *i2c_clients[6];
    struct v4l2_subdev sd;
    
    struct i2c_client *dc_a;
    struct i2c_client *dc_a_packet;    
    struct i2c_client *dc_a_tc;
    struct i2c_client *dc_b;
    struct i2c_client *dc_b_packet;


	/* input */
	struct tw8842_afe afe;
	struct tw8842_mipirx mipirx;
	struct tw8842_dtva dtva;
	struct tw8842_dtvb dtvb; /* default */
	struct tw8842_lvdsrx1 lvdsrx1;
	struct tw8842_lvdsrx2 lvdsrx2;

	/* output */
	struct tw8842_csi2 tx;
	struct tw8842_panel panel;
	int mipi_power;

    int is_dummy;
};
#define tw8842_afe_to_state(a) container_of(a, struct tw8842_state, afe)
#define tw8842_dtva_to_state(a) container_of(a, struct tw8842_state, dtva)
#define tw8842_mipirx_to_state(a) container_of(a, struct tw8842_state, mipirx)
#define tw8842_dtvb_to_state(a) container_of(a, struct tw8842_state, dtvb)
#define tw8842_lvdsrx1_to_state(a) container_of(a, struct tw8842_state, lvdsrx1)
#define tw8842_lvdsrx2_to_state(a) container_of(a, struct tw8842_state, lvdsrx2)
#define tw8842_csi2_to_state(a) container_of(a, struct tw8842_state, tx)
#define tw8842_sd_to_state(a) container_of(a, struct tw8842_state, sd)

/* ref: include/uapi/linux/v4l2-dv-timings.h */
#define V4L2_DV_BT_CEA_1280X720P59_94 { \
	.type = V4L2_DV_BT_656_1120, \
	V4L2_INIT_BT_TIMINGS(1280, 720, 0, \
		V4L2_DV_HSYNC_POS_POL | V4L2_DV_VSYNC_POS_POL, \
		74176000, 110, 40, 220, 5, 5, 20, 0, 0, 0, \
		V4L2_DV_BT_STD_CEA861, \
		V4L2_DV_FL_CAN_REDUCE_FPS | V4L2_DV_FL_IS_CE_VIDEO | \
		V4L2_DV_FL_HAS_CEA861_VIC, { 0, 0 }, 4) \
}
/* 720P30 reduced blank */
#define V4L2_DV_BT_CEA_1280X720P30R { \
	.type = V4L2_DV_BT_656_1120, \
	V4L2_INIT_BT_TIMINGS(1280, 720, 0, \
		3, \
		32440000, 10, 10, 50, 5, 5, 48, 0, 0, 0, \
		V4L2_DV_BT_STD_CEA861, V4L2_DV_FL_CAN_REDUCE_FPS) \
}
/* 720P30 with 37.125MHz RaspberryPI */
#define V4L2_DV_BT_CEA_1280X720P30_37M { \
	.type = V4L2_DV_BT_656_1120, \
	V4L2_INIT_BT_TIMINGS(1280, 720, 0, \
		V4L2_DV_HSYNC_POS_POL | V4L2_DV_VSYNC_POS_POL, \
		37125000, 110, 40, 220, 5, 5, 20, 0, 0, 0, \
		V4L2_DV_BT_STD_CEA861, V4L2_DV_FL_CAN_REDUCE_FPS, { 0, 0 }, 4) \
}
/* double-clocked 480I */
#define V4L2_DV_BT_CEA_1440X480I59_94 { \
	.type = V4L2_DV_BT_656_1120, \
	V4L2_INIT_BT_TIMINGS(1440, 480, 1, 0, \
		27000000, 38, 124, 114, 4, 3, 15, 4, 3, 16, \
		V4L2_DV_BT_STD_CEA861, \
		V4L2_DV_FL_HALF_LINE | V4L2_DV_FL_IS_CE_VIDEO | \
		V4L2_DV_FL_HAS_PICTURE_ASPECT | V4L2_DV_FL_HAS_CEA861_VIC, \
		{ 4, 3 }, 6) \
}
/* double-clocked 576I */
#define V4L2_DV_BT_CEA_1440X576I50 { \
	.type = V4L2_DV_BT_656_1120, \
	V4L2_INIT_BT_TIMINGS(1440, 576, 1, 0, \
		27000000, 24, 126, 138, 2, 3, 19, 2, 3, 20, \
		V4L2_DV_BT_STD_CEA861, \
		V4L2_DV_FL_HALF_LINE | V4L2_DV_FL_IS_CE_VIDEO | \
		V4L2_DV_FL_HAS_PICTURE_ASPECT | V4L2_DV_FL_HAS_CEA861_VIC, \
		{ 4, 3 }, 21) \
}


struct reg_value {
    u8 reg;
    u8 value;
};

struct reg_multi_value {
    char type[4];
    u16 reg;
    u32 value;
};

int WriteTW8842(struct i2c_client *i2c_client, u8 reg, u8 val);
int WriteTW8842S(struct i2c_client *i2c_client, struct reg_value *config, int size);
int WriteTW8842_smbus(struct i2c_client *i2c_client, u8 reg, u8 val);
int WriteTW8842S_smbus(struct i2c_client *i2c_client, struct reg_value *config, int size);
int WriteTW8842_22(struct i2c_client *i2c_client, u16 reg, u16 val);
int WriteTW8842_24(struct i2c_client *i2c_client, u16 reg, u32 val);
int WriteTW8842S_Multi(struct i2c_client *i2c_client, struct reg_multi_value *config, int size);

int ReadTW8842(struct i2c_client *i2c_client, u8 reg, u8 *val);
int ReadTW8842WordInc(struct i2c_client *i2c_client, u8 reg, u16 *val);
int ReadTW8842_smbus(struct i2c_client *i2c_client, u8 reg, u8 *val);
int ReadTW8842WordInc_LE_smbus(struct i2c_client *i2c_client, u8 reg, u16 *val);
int ReadTW8842_22(struct i2c_client *i2c_client, u16 reg, u16 *val);
int ReadTW8842_24(struct i2c_client *i2c_client, u16 reg, u32 *val);


//--------------------------------------------
//global utilities
void tw8842_convert_fps_to_internal100(
	struct v4l2_subdev_frame_interval *dest_fi, 
	struct v4l2_subdev_frame_interval *src_fi);
void tw8842_convert_fps_from_internal100(
	struct v4l2_subdev_frame_interval *dest_fi, 
	struct v4l2_subdev_frame_interval *src_fi);
u32 tw8842_convert_media_bus_fmt_to_pixelformat(u32 media_bus_fmt);

void tw8842_convert_code_to_str(u32 media_bus_code, char *str);
void tw8842_convert_field_to_str(u32 field, char *str);
void tw8842_convert_input_to_str(int input, char *str);

void tw8842_convert_pixelformat_to_str(u32 pixelformat, char *str);
void tw8842_pr_mbus_framefmt(
	const char *func, 
	struct tw8842_state *state,
	struct v4l2_mbus_framefmt *mbusformat);
	
void tw8842_print_dtv_info(const char *func, 
    struct tw8842_state *state,
    struct v4l2_mbus_framefmt *format, 
    struct v4l2_dv_timings *timings,
    struct v4l2_subdev_frame_interval *fi);	
void tw8842_print_format(const char *func,  struct v4l2_mbus_framefmt *format);

	
void tw8842_fill_format(struct v4l2_mbus_framefmt *format, struct v4l2_dv_timings *timings);
int  tw8842_fill_timings(struct v4l2_dv_timings *timings, 
    struct v4l2_mbus_framefmt *format, struct v4l2_subdev_frame_interval *fi);
    
//--------------------------------------------
//download register values
#define SIL9135_MODE_RGB24      0
#define SIL9135_MODE_YUV24      1
#define SIL9135_MODE_CVBS       2
#define SIL9135_MODE_YUV16      3
int  tw8842_init_sil9135(struct tw8842_state *state, int is_dc_b, int mode);
int  tw8842_setup_tc3587_regs(struct tw8842_state *state, struct v4l2_subdev_format *sdformat);

int  tw8842_reset(struct tw8842_state *state);
int  tw8842_check_vdloss(struct tw8842_state *state, int input);
int  tw8842_check_vdloss_wait(struct tw8842_state *state, int input, int wait);

int  tw8842_setup_dtv_regs(struct tw8842_state *state, int is_dc_b, struct v4l2_mbus_framefmt *format);
int  tw8842_setup_dtv_polarity(struct tw8842_state *state, int is_dc_b, struct v4l2_bt_timings *bt);
int  tw8842_setup_lvdsrx_polarity(struct tw8842_state *state, int is_lvdsrx2, struct v4l2_bt_timings *bt);
int  tw8842_scaler_set_input(struct tw8842_state *state);
int  tw8842_setup_scaler_regs(struct tw8842_state *state, int input);

int  tw8842_mipi_set_input(struct tw8842_state *state);
int  tw8842_mipi_power(struct tw8842_state *state, bool on);
void tw8842_mipi_power_offon(struct tw8842_state *state);
int  tw8842_mipi_reset(struct tw8842_state *state, int flag_set);
void tw8842_mipi_reset_offon(struct tw8842_state *state);
int  tw8842_mipi_set_virtual_channel(struct tw8842_state *state, unsigned int vc);
int  tw8842_mipi_check_MipiOn(struct tw8842_state *state);
int  tw8842_wait_1_frame(struct tw8842_state *state, struct v4l2_subdev_frame_interval *fi);

int  tw8842_dtv_fill_dv_timings(struct tw8842_state *state, int input,
		struct v4l2_dv_timings *timings);

int  tw8842_mipi_update_afe(struct tw8842_state *state);
int  tw8842_mipi_update_dtv(struct tw8842_state *state);


void tw8842_subdev_init(struct v4l2_subdev *sd, struct tw8842_state *state,
			 const struct v4l2_subdev_ops *ops, u32 function,
			 const char *ident);
int  tw8842_register_subdevs(struct tw8842_state *state,
			     struct v4l2_device *v4l2_dev);

int  tw8842_afe_init(struct tw8842_afe *afe);
void tw8842_afe_cleanup(struct tw8842_afe *afe);
void tw8842_wait_afe_field(struct tw8842_state *state, int f);


int  tw8842_dtva_init(struct tw8842_state *state, struct tw8842_dtva *dtv);
void tw8842_dtva_cleanup(struct tw8842_dtva *dtv);

int  tw8842_mipirx_init(struct tw8842_state *state, struct tw8842_mipirx *rx);
void tw8842_mipirx_cleanup(struct tw8842_mipirx *rx);

int  tw8842_dtvb_init(struct tw8842_state *state, struct tw8842_dtvb *dtv);
void tw8842_dtvb_cleanup(struct tw8842_dtvb *dtv);

int  tw8842_lvdsrx1_init(struct tw8842_state *state, struct tw8842_lvdsrx1 *lvdsrx1);
void tw8842_lvdsrx1_cleanup(struct tw8842_lvdsrx1 *lvdsrx1);
int  tw8842_lvdsrx2_init(struct tw8842_state *state, struct tw8842_lvdsrx2 *lvdsrx2);
void tw8842_lvdsrx2_cleanup(struct tw8842_lvdsrx2 *lvdsrx2);

int  tw8842_csi2_init(struct tw8842_state *state, struct tw8842_csi2 *tx);
void tw8842_csi2_cleanup(struct tw8842_csi2 *tx);
int  tw8842_csi2_set_pixelrate(struct v4l2_subdev *sd, s64 rate);

#endif /* _TW8842_H_ */
