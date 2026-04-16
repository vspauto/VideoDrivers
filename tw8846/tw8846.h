#include <linux/i2c.h>

#ifndef _TW8846_H_
#define _TW8846_H_

//#define BK_USE_FIELD_ALTERNATE
//#define BK_USE_FIELD_INTERLACED_F


/* I2C slave addresses */
#define TW8846_I2C_IO   0x44
#define TW8846_CHIP_ID  0x46

#define TW8846_REDUCE_LINKS

#ifdef TW8846_REDUCE_LINKS
enum tw8846_ports {
	TW8846_PORT_AIN0 = 0,
	TW8846_PORT_AIN1 = 1,
	TW8846_PORT_DTVA = 2, 
	TW8846_PORT_CSI2 = 3,		/* output: MIPI_TX */
	TW8846_PORT_MAX = 4,
};
#else
enum tw8846_ports {
	TW8846_PORT_AIN0 = 0,
	TW8846_PORT_AIN1 = 1,
	TW8846_PORT_DTVA = 2, 
	TW8846_PORT_DTVB = 3, 
	TW8846_PORT_LVDSRX1 = 4, 
	TW8846_PORT_LVDSRX2 = 5, 
	TW8846_PORT_CSI2 = 6,		/* output: MIPI_TX */
	TW8846_PORT_VP1 = 7, 		/* output: ->TCon, SRGB,FPLSB, LVDS */
	TW8846_PORT_VP2 = 8, 		/* output: ->TCon, SRGB,FPLSB, LVDS */
	TW8846_PORT_MAX = 9,
};
#endif

#ifdef TW8846_REDUCE_LINKS
enum tw8846_csi2_pads {
	TW8846_CSI2_AFE_SINK,
	TW8846_CSI2_DTVA1_SINK, /* <--default sink */
	TW8846_CSI2_SOURCE,
	TW8846_CSI2_NR_PADS,
};
#else
enum tw8846_csi2_pads {
	TW8846_CSI2_AFE_SINK,
	TW8846_CSI2_DTVA1_SINK, /* <--default sink */
	TW8846_CSI2_DTVA2_SINK,
	TW8846_CSI2_DTVB1_SINK,
	TW8846_CSI2_DTVB2_SINK,
	TW8846_CSI2_LVDSRX1_SINK,
	TW8846_CSI2_LVDSRX2_SINK,
	TW8846_CSI2_VP2_SINK,
	TW8846_CSI2_SOURCE,
	TW8846_CSI2_NR_PADS,
};
#endif

struct tw8846_csi2 {
	struct tw8846_state *state;
	struct v4l2_mbus_framefmt format;
	struct v4l2_dv_timings timings;

	struct media_pad pads[TW8846_CSI2_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;

	unsigned int lane;
	unsigned int vc_ch;

	unsigned int input;
};
#define notifier_to_csi2(n) container_of(n, struct tw8846_csi2, notifier)
#define tw8846_sd_to_csi2(sd) container_of(sd, struct tw8846_csi2, sd)
#define TW8846_CSI2_MAX_SUBDEVS 1

#ifdef TW8846_REDUCE_LINKS
enum tw8846_afe_pads {
	TW8846_AFE_AIN0_SINK,
	TW8846_AFE_AIN1_SINK,
	TW8846_AFE_CSI2_SOURCE,
	TW8846_AFE_NR_PADS,
};
#else
enum tw8846_afe_pads {
	TW8846_AFE_AIN0_SINK,
	TW8846_AFE_AIN1_SINK,
	TW8846_AFE_CSI2_SOURCE,
	TW8846_AFE_VP1_SOURCE,  
	TW8846_AFE_VP2_SOURCE,
	TW8846_AFE_NR_PADS,
};
#endif
struct tw8846_afe {
	struct media_pad pads[TW8846_AFE_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	struct v4l2_mbus_framefmt format;

	bool streaming;
	v4l2_std_id curr_norm;
	unsigned int csi2_input;
};
#define tw8846_ctrl_to_afe(ctrl) \
	container_of(ctrl->handler, struct tw8846_afe, ctrl_hdl)
#define tw8846_sd_to_afe(sd) container_of(sd, struct tw8846_afe, sd)

/*
	mode0	24bit-dtva1
	mode1	16bit-dtva1, 8bit-dtva2			
*/
#ifdef TW8846_REDUCE_LINKS
enum tw8846_dtva_pads { /* support 2:SINK 3:SOURCE */
	TW8846_DTVA1_SINK,
	TW8846_DTVA_CSI2_SOURCE, 
	TW8846_DTVA_NR_PADS,
};
#else
enum tw8846_dtva_pads { /* support 2:SINK 3:SOURCE */
	TW8846_DTVA1_SINK,
	TW8846_DTVA2_SINK,
	TW8846_DTVA_CSI2_SOURCE, 
	TW8846_DTVA_VP1_SOURCE,
	TW8846_DTVA_VP2_SOURCE,
	TW8846_DTVA_NR_PADS,
};
#endif
struct tw8846_dtva {
	struct media_pad pads[TW8846_DTVA_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	struct v4l2_mbus_framefmt format;

	struct v4l2_dv_timings timings;
	int double_clocked; /* for 1440x240 I 27MHz */
	struct v4l2_fract aspect_ratio;

	bool streaming;

	unsigned int mode;
	int csi2_input;
	int vp1_input;
	int vp2_input;
	unsigned int use_lane; /* move to csi2 */
};
#define tw8846_ctrl_to_dtva(ctrl) \
	container_of(ctrl->handler, struct tw8846_dtva, ctrl_hdl)
#define tw8846_sd_to_dtva(sd) container_of(sd, struct tw8846_dtva, sd)

/*
	mode0	24bit-dtvb1
	mode1	16bit-dtvb1, 8bit-dtvb2			
	mode2	16bit-dtvb2, lvdsrx1
	mode3	8bit-dtvb1, 8bit-dtvb2, lvdsrx1
	mode4	8bit-dtvb2, lvdsrx1, lvdsrx2
*/
enum tw8846_dtvb_pads { /* support 3:SINK 3:SOURCE */
	TW8846_DTVB1_SINK,
	TW8846_DTVB2_SINK,
	TW8846_LVDSRX1_SINK,
	TW8846_LVDSRX2_SINK,
	TW8846_DTVB_CSI2_SOURCE,
	TW8846_DTVB_VP1_SOURCE,
	TW8846_DTVB_VP2_SOURCE,
	TW8846_DTVB_NR_PADS,
};
struct tw8846_dtvb {
	struct media_pad pads[TW8846_DTVB_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	struct v4l2_mbus_framefmt format;

	bool streaming;
	v4l2_std_id curr_norm;
	unsigned int mode;
	int csitx_input;
	int vp1_input;
	int vp2_input;
};
#define tw8846_ctrl_to_dtvb(ctrl) \
	container_of(ctrl->handler, struct tw8846_dtvb, ctrl_hdl)
#define tw8846_sd_to_dtvb(sd) container_of(sd, struct tw8846_dtvb, sd)

enum tw8846_vp1_pads {
	TW8846_VP1_AFE_SINK,
	TW8846_VP1_DTVA1_SINK,
	TW8846_VP1_DTVA2_SINK,
	TW8846_VP1_DTVB1_SINK,
	TW8846_VP1_DTVB2_SINK,
	TW8846_VP1_LVDSRX1_SINK,
	TW8846_VP1_LVDSRX2_SINK,
	TW8846_VP1_TCON_SOURCE,
	TW8846_VP1_SRGB_SOURCE,
	TW8846_VP1_FPLSB_SOURCE,
	TW8846_VP1_LVDSTX_SOURCE,
	TW8846_VP1_NR_PADS,
};
struct tw8846_vp1 {
	struct media_pad pads[TW8846_VP1_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	struct v4l2_mbus_framefmt format;

	bool streaming;
	v4l2_std_id curr_norm;
	unsigned int input;
	unsigned int output;
};
#define tw8846_ctrl_to_vp1(ctrl) \
	container_of(ctrl->handler, struct tw8846_vp1, ctrl_hdl)
#define tw8846_sd_to_vp1(sd) container_of(sd, struct tw8846_vp1, sd)

enum tw8846_vp2_pads {
	TW8846_VP2_AFE_SINK,
	TW8846_VP2_DTVA1_SINK,
	TW8846_VP2_DTVA2_SINK,
	TW8846_VP2_DTVB1_SINK,
	TW8846_VP2_DTVB2_SINK,
	TW8846_VP2_LVDSRX1_SINK,
	TW8846_VP2_LVDSRX2_SINK,
	TW8846_VP2_TCON_SOURCE,
	TW8846_VP2_SRGB_SOURCE,
	TW8846_VP2_FPLSB_SOURCE,
	TW8846_VP2_LVDSTX_SOURCE, /* fixed to LVDSTX2 */
	TW8846_VP2_NR_PADS,
};
struct tw8846_vp2 {
	struct media_pad pads[TW8846_VP2_NR_PADS];
	struct v4l2_ctrl_handler ctrl_hdl;
	struct v4l2_subdev sd;
	struct v4l2_mbus_framefmt format;

	bool streaming;
	v4l2_std_id curr_norm;
	unsigned int input;
	unsigned int output;
};
#define tw8846_ctrl_to_vp2(ctrl) \
	container_of(ctrl->handler, struct tw8846_vp2, ctrl_hdl)
#define tw8846_sd_to_vp2(sd) container_of(sd, struct tw8846_vp2, sd)


struct tw8846_state {
	struct device *dev;
	struct i2c_client *client;
	struct mutex mutex;

	struct device_node *endpoints[TW8846_PORT_MAX];

    struct i2c_client *i2c_clients[1];
    struct v4l2_subdev sd;

	/* input */
	struct tw8846_afe afe;
	struct tw8846_dtva dtva;
	struct tw8846_dtvb dtvb;
	//struct tw8846_lvdsrx1 lvdsrx1;
	//struct tw8846_lvdsrx2 lvdsrx2;

	/* output */
	struct tw8846_csi2 tx;
	struct tw8846_vp1 vp1;
	struct tw8846_vp2 vp2;

    int is_dummy;
};

#define tw8846_afe_to_state(a) container_of(a, struct tw8846_state, afe)
#define tw8846_dtva_to_state(a) container_of(a, struct tw8846_state, dtva)
#define tw8846_dtvb_to_state(a) container_of(a, struct tw8846_state, dtvb)
#define tw8846_csi2_to_state(a) container_of(a, struct tw8846_state, tx)
#define tw8846_vp1_to_state(a) container_of(a, struct tw8846_state, vp1)
#define tw8846_vp2_to_state(a) container_of(a, struct tw8846_state, vp2)

#define tw_err(a, fmt, arg...)	dev_err(a->dev, fmt, ##arg)
#define tw_info(a, fmt, arg...) dev_info(a->dev, fmt, ##arg)
#define tw_dbg(a, fmt, arg...)	dev_dbg(a->dev, fmt, ##arg)

struct reg_value {
    u8 reg;
    u8 value;
};

int WriteTW88(struct i2c_client *i2c_client, u8 reg, u8 val);
int WriteTW88S(struct i2c_client *i2c_client, struct reg_value *config, int size);
int WriteTW88S_debug(struct i2c_client *i2c_client, struct reg_value *config, int size);
int ReadTW88(struct i2c_client *i2c_client, u8 reg);
#define ReadTW88WordInc(client, RESULT, REG1) \
    RESULT = ReadTW88(client, REG1); \
    RESULT <<= 8; \
    RESULT |= ReadTW88(client, REG1+1)

static inline struct v4l2_subdev *tw8846_get_remote_sd(struct media_pad *pad)
{
	pad = media_entity_remote_pad(pad);
	if (!pad)
		return NULL;

	return media_entity_to_v4l2_subdev(pad->entity);
}

void tw8846_subdev_init(struct v4l2_subdev *sd, struct tw8846_state *state,
			 const struct v4l2_subdev_ops *ops, u32 function,
			 const char *ident);

int tw8846_register_subdevs(struct tw8846_state *state,
			     struct v4l2_device *v4l2_dev);

int tw8846_mipi_power(struct tw8846_state *state, bool on);
int tw8846_mipi_reset(struct tw8846_state *state, int flag_set);
void tw8846_mipi_power_offon(struct tw8846_state *state);
void tw8846_mipi_reset_offon(struct tw8846_state *state);
int tw8846_mipi_check_MipiOn(struct tw8846_state *state);
int tw8846_reset(struct tw8846_state *state);

int tw8846_set_mipi_video_standard(struct tw8846_state *state, v4l2_std_id std);
int tw8846_measure_start_wait(struct tw8846_state *state,int max_wait);
int tw8846_mipi_update_dtv(struct tw8846_state *state, struct v4l2_mbus_framefmt *format, unsigned int fps);
int tw8846_mipi_update_afe(struct tw8846_state *state);
int tw8846_dtv_fill_dv_timings(struct v4l2_subdev *sd, struct v4l2_dv_timings *timings);


int tw8846_afe_init(struct tw8846_afe *afe);
void tw8846_afe_cleanup(struct tw8846_afe *afe);

int tw8846_dtva_init(struct tw8846_state *state, struct tw8846_dtva *dtv);
void tw8846_dtva_cleanup(struct tw8846_dtva *dtv);

int tw8846_dtvb_init(struct tw8846_dtva *dtv);
void tw8846_dtvb_cleanup(struct tw8846_dtva *dtv);

int tw8846_csi2_init(struct tw8846_state *state, struct tw8846_csi2 *tx);
void tw8846_csi2_cleanup(struct tw8846_csi2 *tx);
int tw8846_csi2_set_pixelrate(struct v4l2_subdev *sd, s64 rate);

int tw8846_vp1_init(struct tw8846_vp1 *vp);
void tw8846_vp1_cleanup(struct tw8846_vp1 *vp);
int tw8846_vp2_init(struct tw8846_vp2 *vp);
void tw8846_vp2_cleanup(struct tw8846_vp2 *vp);

#endif /* _TW8846_H_ */
