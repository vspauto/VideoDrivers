/*
 * Driver for Renesas TW8842 Digital receiver
 *
 * Copyright (C) 2018 Renesas Electronics Corp.
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 */
#define DEBUG

#include <linux/delay.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-dv-timings.h>
#include <media/v4l2-ioctl.h>
#include <uapi/linux/v4l2-dv-timings.h>
#include "tw8842.h"

//#ifdef CONFIG_BK_PR_ERR_MESSAGE
	#define	bk_pr_err(fmt,args...) pr_err(fmt,##args)
	#define	bk_pr_debug(fmt,args...) pr_debug(fmt,##args)
//#else
//	#define	bk_pr_err(fmt,args...)
//  #define	bk_pr_debug(fmt,args...)
//#endif

//----------------------------------------
//BKFYI see videodev2.h:
//BKFYI see v4l2-dv-timings.h:
//----------------------------------------

struct tw8842_dtv_video_standards {
	struct v4l2_dv_timings timings;
	u8 vid_std;	
	u32 numerator;
	u32 denominator;	
};

static const struct tw8842_dtv_video_standards tw8842_dtv_video_standards[] = {
	{ V4L2_DV_BT_CEA_720X480P59_94,    2, 1,60 },     //0:480P
	{ V4L2_DV_BT_CEA_720X576P50, 	  17, 1,50 },     //1:576P    
	{ V4L2_DV_BT_CEA_1280X720P60, 	   4, 1,60 },     //2:720P60
	{ V4L2_DV_BT_CEA_1280X720P59_94,   4, 100,5994 }, //3:720P 59.94Hz
	{ V4L2_DV_BT_CEA_1920X1080P60, 	  16, 1,60 },     //4:1080P60
	{ V4L2_DV_BT_CEA_720X480I59_94,    6, 1,30 },     //5 for 480I(NTSC)
	{ V4L2_DV_BT_CEA_720X576I50,	  21, 1,25 },     //6 for 576I(PAL)
	
	{ V4L2_DV_BT_CEA_1280X720P30_37M, 63, 1,30 },	  //7:720P30_37M. 720P60 with Half Pixelclock.
	{ V4L2_DV_BT_CEA_1280X720P30, 	  62, 1,30 },     //8:720P30_74M. with big hblank
	{ V4L2_DV_BT_CEA_1920X1080P30, 	  34, 1,30 },     //9:1080P30. Need to implement

	{ V4L2_DV_BT_CEA_1280X720P30R, 	  64, 1,30 },     //10:720P30 with reduced blank. 32.44MHz
	{ V4L2_DV_BT_CEA_640X480P59_94,    1, 1,60 },	  //11:640x480 --Not Support
};
#define TW8842_DTV_VIDEO_ID_480P       0
#define TW8842_DTV_VIDEO_ID_576P       1
#define TW8842_DTV_VIDEO_ID_720P60     2
#define TW8842_DTV_VIDEO_ID_1080P60    4
#define TW8842_DTV_VIDEO_ID_720P30     7
#define TW8842_DTV_VIDEO_ID_1080P30    9
#define TW8842_DTV_VIDEO_ID_MAX        12




/* -----------------------------------------------------------------------------
 * SIL9136 
 */
/** 
 * read format from SIL9135
 *
 * return 
 *   sdformat->format.width
 *   sdformat->format.height
 *   sdformat->format.field
 *   sdformat->format.code
 *    
 * R4A[3] CSC_R2Y  Convert RGB to YCbCr
 * R4A[1] DNSMP    Down Sample 4:4:4 to 4:2:2
 *
 * R4F[4:0]R4E[7:0] hDE
 * R51[2:0]R50[7:0] vDE
 * R55[3] Interlaced
 * R55[1] vPol
 * R55[0] hPol
 * R5F[7:0] the auto video output format for AVC mode:
 *  0x00    Digital RGB output. MEDIA_BUS_FMT_RGB888_1X24 = DTVB_SIL9135_RGB24_VIDEO
 *  0x80    Digital 4:4:4 output, MEDIA_BUS_FMT_MEDIA_BUS_FMT_YUV8_1X24
 *  0xC0    Digital 8-bit 4:2:2 YCbCr output. MEDIA_BUS_FMT_UYVY8_1X16 = DTVB_SIL9135_YUV16_VIDEO
 * R81[3:0]
 *  000xb = 8 bits per pixel, 1x clock MEDIA_BUS_FMT_UYVY8_2X8 = DTVB_SIL9135_YUV8_VIDEO
 *  001xb = 8 bits per pixel, 2x clock MEDIA_BUS_FMT_UYVY8_2X8 = DTVB_SIL9135_YUV8_2X_VIDEO
 *
 * RB5[2] AVC_EN. 
 *  the read-back states of the following register fields
 *  are controlled by the AVC logic:
 *           0x60:0x08[7:6,5:4]
 *           0x60:0x48[2,1,0]
 *           0x60:0x49[3,2]
 *           0x60:0x4A[7:1]
 *           0x60:0x4B[7:0]
 *           0x60:0x4C[7:0]
 *           0x60:0x4D[7:0]
 *  When AVC_EN is set to 0, the read-back state of these registers is always
 *  the default or the value that was last written from the I 2 C port. Setting
 *  AVC_EN to 1 does not affect the value in the registers after AVC_EN is later
 *  set to 0.
 *
 */
static int sil9135_get_format(struct tw8842_state *state, 
    int is_dc_b, 
    struct v4l2_subdev_format *sdformat)
{
	struct i2c_client *dc_client;
	u8 bTemp;
    u16 whDE,wvDE;
    int ret;
    int hPol,vPol;

	if(state->is_dummy) {
		return 0;
	}

    if(is_dc_b == DAUGHTER_CARD_B)
        dc_client = state->dc_b;
    else
        dc_client = state->dc_a;

    if(dc_client == NULL) {
        bk_pr_debug("Err %s dc_%s==NULL\n",__func__, is_dc_b ? "b":"a");
        return 0;
    }    
    
    /* Read hDE */
    ret = ReadTW8842WordInc_LE_smbus(dc_client, 0x4E, &whDE);
    if(ret) {
        bk_pr_debug("Err %s dc_%s Read\n",__func__, is_dc_b ? "b":"a");
        return 0;        
    }        
    sdformat->format.width = whDE;

    /* Read vDE */       
    ReadTW8842WordInc_LE_smbus(dc_client, 0x50, &wvDE);
    sdformat->format.height = wvDE;

    /* Read Interlaced */
    ReadTW8842_smbus(dc_client, 0x55, &bTemp);
    if(bTemp & 0x04) sdformat->format.field = V4L2_FIELD_INTERLACED;
    else             sdformat->format.field = V4L2_FIELD_NONE;
    
    /* Read Polarity */
    hPol = 0;
    vPol = 0;
    if(bTemp & 0x01) hPol = 1;
    if(bTemp & 0x02) vPol = 1;

        
    ReadTW8842_smbus(dc_client, 0xB5, &bTemp);
    if(bTemp & 0x04) {
        /* AVC_EN */
        ReadTW8842_smbus(dc_client, 0x5F, &bTemp);
        if(bTemp==0xC0)
            sdformat->format.code = MEDIA_BUS_FMT_UYVY8_1X16;    
        else if(bTemp==0x00)
            sdformat->format.code = MEDIA_BUS_FMT_RGB888_1X24;    
        else {
            bk_pr_err("Err %s R5F=0x%x\n",__func__,bTemp);
            return 1;
        }
    }
    else {
        ReadTW8842_smbus(dc_client, 0x4A, &bTemp);
        if((bTemp & 0x0A) ==0x0A)
            sdformat->format.code = MEDIA_BUS_FMT_UYVY8_1X16;
        else if((bTemp & 0x0A) ==0x00)                            
            sdformat->format.code = MEDIA_BUS_FMT_RGB888_1X24;
        else  {              
            bk_pr_err("Err %s R4A=0x%x\n",__func__,bTemp);
            return 1;
        }                    
    }
    bk_pr_debug("%s %dx%d%s %s hPol:%d vPol:%d\n",
        __func__,
        sdformat->format.width,sdformat->format.height,
        sdformat->format.field == V4L2_FIELD_NONE ? "P" : "I",
        sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? "RGB":"UYVY",
        hPol,vPol
        );         
    return 0;
}        

/**
 * wait format->width,format->height,format->field
 *
 */
int tw8842_wait_sil9135_format(struct tw8842_state *state, int is_dc_b, struct v4l2_mbus_framefmt *format)
{
	struct i2c_client *dc_client;
    volatile u16 whDE,wvDE;
    volatile u8 bTemp;
    u32 height;
    u32 field;    
    int i;
    int ret;
    
    if(is_dc_b == DAUGHTER_CARD_B)
        dc_client = state->dc_b;
    else
        dc_client = state->dc_a;

    if(dc_client == NULL) {
        bk_pr_debug("Err %s dc_%s==NULL\n",__func__, is_dc_b ? "b":"a");
        return 1;
    }    
    
    height = format->height;
    if(format->field == V4L2_FIELD_INTERLACED
    || format->field == V4L2_FIELD_ALTERNATE)
        height /= 2;
    
    /* wait---max 100ms */
    for(i=0; i < 1000; i++) {

        ret = ReadTW8842WordInc_LE_smbus(dc_client, 0x4E, (u16 *)&whDE);
        if(ret) {
            bk_pr_debug("Err %s dc_%s Read\n",__func__, is_dc_b ? "b":"a");
            return 2;        
        }        
        ReadTW8842WordInc_LE_smbus(dc_client, 0x50, (u16 *)&wvDE);
        
        /* Read Interlaced */
        ReadTW8842_smbus(dc_client, 0x55, (u8 *)&bTemp);
        if(bTemp & 0x04) field = V4L2_FIELD_INTERLACED;
        else             field = V4L2_FIELD_NONE;

        if(format->width == whDE
        && height == wvDE
        && format->field == field) {
            bk_pr_debug("%s success at %d %dx%d%s\n", __func__, i,
                whDE, wvDE, field == V4L2_FIELD_NONE ? "P":"I"); 
            return 0;
        }

		/* 10us~20ms use usleep_range() */
		usleep_range(100,200);		
    }
    bk_pr_debug("%s failed read %dx%d%s\n", __func__, whDE, wvDE, field == V4L2_FIELD_NONE ? "P":"I");
    return 3;        
}

/* -----------------------------------------------------------------------------
 * TC3587 
 */
/**
 * Read format from TC3587
 *
 *  R0004[1:0] DataLane
 *  R0008[7:4]  6:YUV422_8-bit 3:RGB888
 *  R0022[15:0] WC
 */
static int tc3587_get_format_readonly(struct tw8842_state *state)
{
    u16 wTemp;
    u8 DataLane;
    char FormatStr[10];
    int ret;
    
    if(state->dc_a_tc == NULL) {
        bk_pr_debug("Debug %s state->dc_a_tc == NULL", __func__);
        return 1;
    }
    
    ret=ReadTW8842_22(state->dc_a_tc, 0x0004, &wTemp);
    DataLane = (wTemp & 0x0003) +1;
    
    ret=ReadTW8842_22(state->dc_a_tc, 0x0008, &wTemp);
    wTemp &= 0x00F0;
    wTemp >>= 4;
    switch(wTemp) {
    case  3: strcpy(FormatStr, "RGB888");    break;
    case  6: strcpy(FormatStr, "YUV422");    break;
    case  9: strcpy(FormatStr, "YUV422_10"); break;
    case 10: strcpy(FormatStr, "YUV444");    break;
    default: sprintf(FormatStr,"[%d]", wTemp);  break;
    }
        
    ret=ReadTW8842_22(state->dc_a_tc, 0x0022, &wTemp);

    bk_pr_debug("%s DC_A TC358748 DataLane=%d Format=%s WC=%d\n",
        __func__,
        DataLane, FormatStr, wTemp);

    return 0;
}




/* -----------------------------------------------------------------------------
 * Internal 
 */
#define TW8842_MEASURE_SRC_DEC		0
#define TW8842_MEASURE_SRC_MIPIRX	1
#define TW8842_MEASURE_SRC_DTVA		2
#define TW8842_MEASURE_SRC_DTVB 	4
#define TW8842_MEASURE_SRC_LVDSRX1	6
#define TW8842_MEASURE_SRC_LVDSRX2	7


static int tw8842_convert_input_to_measure_src(int input)
{
    switch(input) {
	case TW8842_CSI2_AFE_SINK:      return TW8842_MEASURE_SRC_DEC;
	case TW8842_CSI2_MIPIRX_SINK:   return TW8842_MEASURE_SRC_MIPIRX; 
	case TW8842_CSI2_DTVA_SINK:     return TW8842_MEASURE_SRC_DTVA; 
	case TW8842_CSI2_DTVB_SINK:     return TW8842_MEASURE_SRC_DTVB;
	case TW8842_CSI2_LVDSRX1_SINK:  return TW8842_MEASURE_SRC_LVDSRX1;
	case TW8842_CSI2_LVDSRX2_SINK:  return TW8842_MEASURE_SRC_LVDSRX2;
	default:
	    bk_pr_err("Err %s invalid input [%d]\n",__func__,input);
	    break;
	}
	return TW8842_MEASURE_SRC_DTVB;
}


/**
 * Prepare Measure
 *
 *	TW8842 have 2 measuremet blocks.
 *	MIPIRX and DTVA uses the first measurement block, and
 *	the others are using the second measurement block.
 *	You can select any measure block.
 * ---measure1---
 * R508[7:4] measure input
 * R508[3:2] Field Select 00:Odd 01:Even 1x:AnyField. def:00
 * ---measure2---
 * R908[7:4] measure input
 * R908[3:2] Field Select 00:Odd 01:Even 1x:AnyField. def:00
 *
 * BKNote: If you want to use EvenField, 
 *  Enable R050[7] and assign R054[] on DTVA.
 *  Enable R0B0[7] and assign R0B4[] on DTVB.
 */
static int tw8842_measure_init(struct tw8842_state *state, int measure_input)
{
	struct i2c_client *client = state->client;
    u8 bTemp;
    
	if(state->is_dummy) {
		return 0;
	}

    switch(measure_input) {
    case TW8842_MEASURE_SRC_DTVB:
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        WriteTW8842(client, 0xFF, 0x05);
        break;                
    }

    /* select measure source : for example TW8842_MEASURE_SRC_DTVA */
    /* BKNote: I did not change R508[3:2],R908[3:2]. The default is 00:Odd field */
    /* BKNote: If use Odd(the default) 1080P is failed. Use Any */   
    bTemp = (measure_input << 4); 
    bTemp |= 0x08; /* select Any */   
    WriteTW8842(client, 0x08, bTemp);
    
    /* select 27MHz for vFreq */
    ReadTW8842(client, 0x09, &bTemp);
    WriteTW8842(client, 0x09, bTemp | 0x80);
        
    return 0;   
}

/**
 * Start Measure and wait
 *
 *	TW8842 measurement block need one full frame, or two full fields.
 *	It needs max 50ms (1/60 *3).	
 */
static int tw8842_measure_start_wait(struct tw8842_state *state, int measure_input, int max_wait)
{
	struct i2c_client *client = state->client;
    volatile u8 bTemp;
    int loop = max_wait;

	if(state->is_dummy) {
		return 0;
	}

    switch(measure_input) {
    case TW8842_MEASURE_SRC_DTVB:
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        /* measure 2 */
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        /* measure 1 */
        WriteTW8842(client, 0xFF, 0x05);
        break;                
    }
    	
	ReadTW8842(client, 0x08, (u8 *)&bTemp);    
    WriteTW8842(client, 0x08, bTemp | 0x01);    

    while(loop) {
        ReadTW8842(client, 0x08, (u8 *)&bTemp);
        if((bTemp & 0x01)==0)
            break;
        
		usleep_range(1000,1100);
        loop--;
    }          
    if(loop==0)
        return -1;  
    
    return 0;
}


#define MEAS1_REG_VPERIOD_522       0x22
#define MEAS1_REG_HRISE2FALL_526    0x26
#define MEAS1_REG_HRISE2ACTEND_528  0x28
#define MEAS1_REG_VPLUSE_W_52A      0x2A
#define MEAS1_REG_VRISE_PCNT_52C    0x2C
#define MEAS1_REG_HSTART_530        0x30
#define MEAS1_REG_HEND_534          0x34
#define MEAS1_REG_VSTART_538        0x38
#define MEAS1_REG_VEND_53C          0x3C
#define MEAS1_REG_VPERIOD_27M_545   0x45       

/**
 * Read measured results
 */
static int tw8842_measure_read(	
	struct tw8842_state *state,
	int measure_input,
	struct v4l2_dv_timings *timings,
	u8 *double_clocked)
{
	struct i2c_client *client = state->client;
	struct v4l2_bt_timings *bt = &timings->bt;
	u16 wStart;
	u16 Rise2Fall;
    u16 hPeriod, vPeriod;
    u32 dTemp;
	u16 wTemp;
	u8 bTemp;
    u32 vFreq;
	int ret;
	int interlaced;

    switch(measure_input) {
    case TW8842_MEASURE_SRC_DTVB:
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        /* measure 2 */
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        /* measure 1 */
        WriteTW8842(client, 0xFF, 0x05);
        break;                
    }

	/* vertical */
    ReadTW8842WordInc(client, MEAS1_REG_VPERIOD_522, &vPeriod);    
    ReadTW8842WordInc(client, MEAS1_REG_VSTART_538, &wStart);
    ReadTW8842WordInc(client, MEAS1_REG_VEND_53C, &wTemp);       
    bt->height = wTemp - wStart + 1;  
    ReadTW8842WordInc(client, MEAS1_REG_VPLUSE_W_52A, &Rise2Fall); 

    if(Rise2Fall > bt->height) {
        bt->vbackporch = wStart;
        bt->vsync = vPeriod - Rise2Fall ;
    }        
    else {
        bt->polarities |= V4L2_DV_VSYNC_POS_POL;
        bt->vbackporch = wStart - Rise2Fall;
        bt->vsync = Rise2Fall;
    }            
    bt->vfrontporch = vPeriod - bt->height - bt->vsync - bt->vbackporch;

	/* horizontal */
    ReadTW8842WordInc(client, MEAS1_REG_HSTART_530, &wStart);
    ReadTW8842WordInc(client, MEAS1_REG_HEND_534, &wTemp);
    bt->width = wTemp - wStart + 1;    
	ReadTW8842WordInc(client, MEAS1_REG_HRISE2FALL_526, &Rise2Fall);

    if(Rise2Fall  > bt->width) {
        bt->hbackporch = wStart;        
        bt->hfrontporch = Rise2Fall;

        ReadTW8842WordInc(client, MEAS1_REG_HRISE2ACTEND_528, &wTemp);
        bt->hfrontporch -= wTemp;
                
		/* get hsync on active_low */
		ReadTW8842(client, 0x0A, &bTemp);
        WriteTW8842(client, 0x0A, bTemp | 0x20); 
        ret=tw8842_measure_start_wait(state, measure_input, 50);
        //if(ret) {
        //    pr_err("Err %s fail measure_wait(34)\n",__func__);
        //}
        
        ReadTW8842WordInc(client, MEAS1_REG_HRISE2FALL_526, &Rise2Fall);
        bt->hsync = Rise2Fall;
           
        ReadTW8842(client, 0x0A, &bTemp);
        WriteTW8842(client, 0x0A, bTemp & ~0x20);
        ret=tw8842_measure_start_wait(state, measure_input, 50);
        //if(ret) {
        //    pr_err("Err %s fail measure_wait(34)\n",__func__);
        //}
		hPeriod = bt->width + bt->hfrontporch + bt->hsync + bt->hbackporch;
    }
    else {
        bt->polarities |= V4L2_DV_HSYNC_POS_POL;
        bt->hbackporch = wStart - Rise2Fall;
        bt->hsync = Rise2Fall;
        ReadTW8842WordInc(client, MEAS1_REG_VRISE_PCNT_52C, &hPeriod);
        bt->hfrontporch = hPeriod - bt->width - bt->hsync - bt->hbackporch;         
    }

    /* vFreq */
    ReadTW8842(client, MEAS1_REG_VPERIOD_27M_545, &bTemp);   dTemp=bTemp;    dTemp <<= 8;
    ReadTW8842(client, MEAS1_REG_VPERIOD_27M_545+1, &bTemp); dTemp |= bTemp; dTemp <<= 8;
    ReadTW8842(client, MEAS1_REG_VPERIOD_27M_545+2, &bTemp); dTemp |= bTemp;
    
    vFreq = 27000000;
    vFreq *= 100; /* no float */
    vFreq /= dTemp; 
    if(vFreq == 5993) {
        vFreq += 1;
    }
	interlaced = 0;            
	if(bt->width==720 || bt->width==1440) {
		if(bt->height==240 || bt->height==288) {
			interlaced = 1;
        }
    }        			
    if(bt->width==1920 && bt->height==540) {
		interlaced = 1; 
    }		

	if(interlaced && (hPeriod < bt->width)) {
		hPeriod *= 2;
		bt->hfrontporch = hPeriod - bt->width - bt->hsync - bt->hbackporch;
	}

	if(interlaced) {
		bt->interlaced = V4L2_DV_INTERLACED;
		if(vPeriod % 2) {
			/* we read Odd Field */
			vPeriod--;
			vPeriod *=2;
			vPeriod +=1;
			bt->height *=2;

			bt->il_vfrontporch = bt->vfrontporch;
			bt->il_vsync = bt->vsync;
			bt->il_vbackporch = bt->vbackporch;

			bt->vbackporch--;
		}
		else {
			/* we read Even Field */
			vPeriod *=2;
			vPeriod +=1;
			bt->height *=2;

			bt->il_vfrontporch = bt->vfrontporch;
			bt->il_vsync = bt->vsync;
			bt->il_vbackporch = bt->vbackporch +1;
		}

		if(bt->width==1440) { 
			*double_clocked = 1;

			bt->width /= 2;
			if(bt->hfrontporch %2) {
				bt->hfrontporch /= 2;
				bt->hfrontporch++;
			}
			else {
				bt->hfrontporch /= 2;
			}
			bt->hsync /= 2;
			bt->hbackporch /= 2;
			hPeriod /=2;
		}
		/* convert P to I, for example. 60Hz to 30Hz */
		vFreq /= 2;
	}

    dTemp = hPeriod;
    dTemp *= vPeriod;
	dTemp /= 10;
	dTemp *= vFreq; 
	dTemp /= 10;
    bt->pixelclock = dTemp;  
    // BKFYI If you want to convert as 60, use below 
	//  vFreq += 100;
	//  vFreq /= 100;                
	bk_pr_debug("%s %dx%d%s(%dx%d) %lldHz %d.%02dfps %s\n", 
		"measure_dv_timings", //__func__, 
		bt->width, bt->height,
		bt->interlaced ? "I":"P",  //V4L2_DV_PROGRESSIVE:0, V4L2_DV_INTERLACED:1
		hPeriod,vPeriod,
		bt->pixelclock,
		vFreq /100,  vFreq %100,
	*double_clocked ? "double_clocked":" ");
	
	bk_pr_debug("  hStart:%d vStart:%d\n",bt->hsync + bt->hbackporch,bt->vsync + bt->vbackporch);
	//bk_pr_debug("  %d %d:%d %d",bt->width, bt->hsync, bt->hsync + bt->hbackporch, hPeriod)
	//bk_pr_debug("  %d %d:%d %d",bt->height,bt->vsync, bt->vsync + bt->vbackporch, vPeriod);
	

	return 0;
}

/**
 * Read measured results when input was lvdsrx1 or lvdsrx2.
 */
static int tw8842_measure_read_lvds(	
	struct tw8842_state *state,
	int measure_input,
	struct v4l2_dv_timings *timings,
	u8 *double_clocked)
{
	struct i2c_client *client = state->client;
	struct v4l2_bt_timings *bt = &timings->bt;
	struct v4l2_dv_timings *new_timings;
	u16 hStart, vStart;
    u16 hPeriod, vPeriod;
    u32 dTemp;
	u16 wTemp;
	u8 bTemp;
    u32 vFreq;
    int index;

    switch(measure_input) {
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        /* measure 2 */
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        bk_pr_err("Err %s invalid input %d\n",__func__,measure_input);
        return 1;
    }

	/* vertical */
	ReadTW8842WordInc(client, MEAS1_REG_VPERIOD_522, &vPeriod);
	ReadTW8842WordInc(client, MEAS1_REG_VSTART_538, &vStart);

	/* horizontal */
	ReadTW8842WordInc(client, 0x3E, &hPeriod);
    ReadTW8842WordInc(client, MEAS1_REG_HSTART_530, &hStart);
    ReadTW8842WordInc(client, MEAS1_REG_HEND_534, &wTemp);
    bt->width = wTemp - hStart + 1;
    
    /* vFreq */
    ReadTW8842(client, MEAS1_REG_VPERIOD_27M_545, &bTemp);   dTemp = bTemp;   dTemp <<= 8;
    ReadTW8842(client, MEAS1_REG_VPERIOD_27M_545+1, &bTemp); dTemp |= bTemp;  dTemp <<= 8;
    ReadTW8842(client, MEAS1_REG_VPERIOD_27M_545+2, &bTemp); dTemp |= bTemp;
    
    vFreq = 27000000;
    vFreq *= 100; /* no float */
    vFreq /= dTemp; 
    if(vFreq == 5993)
        vFreq += 1;

	bk_pr_debug("measure hPeriod:%d hActive:%d vPeriod:%d vFreq:%d.%02dfps\n",
		hPeriod,bt->width, vPeriod,
		vFreq /100,  vFreq %100);
	bk_pr_debug("  hStart:%d vStart:%d\n",hStart,vStart); 	
		
		

	*double_clocked = 0; //lvds->double_clocked = 0;

    index = TW8842_DTV_VIDEO_ID_MAX;
	if(bt->width==1920 && hPeriod==2200) {
	    index = TW8842_DTV_VIDEO_ID_1080P60;
	}
	else if(bt->width==1280 && hPeriod==1650) {
	    index = TW8842_DTV_VIDEO_ID_720P60;
	}
	else if(bt->width==720) {
		if(hPeriod==858) {
		    index = TW8842_DTV_VIDEO_ID_480P;
		}
		if(hPeriod==864) {
		    index = TW8842_DTV_VIDEO_ID_576P;
		}
	}
	else if(bt->width==1440) {
		if(hPeriod==1716)
		    index = TW8842_DTV_VIDEO_ID_480P;
		if(hPeriod==1728)
		    index = TW8842_DTV_VIDEO_ID_576P;
		*double_clocked = 1;
	}
    if(index >= TW8842_DTV_VIDEO_ID_MAX) {
		bk_pr_debug("==>something wrong!\n");
        return 1;        
    }
    new_timings = (struct v4l2_dv_timings *)&tw8842_dtv_video_standards[index].timings;
	
    /* update timings */
	timings->bt.width = new_timings->bt.width;
	timings->bt.height = new_timings->bt.height;
	timings->bt.interlaced = new_timings->bt.interlaced;
	timings->bt.hfrontporch = new_timings->bt.hfrontporch;
	timings->bt.hsync = new_timings->bt.hsync;
	timings->bt.hbackporch = new_timings->bt.hbackporch;
	timings->bt.vfrontporch = new_timings->bt.vfrontporch;
	timings->bt.vsync = new_timings->bt.vsync;
	timings->bt.vbackporch = new_timings->bt.vbackporch;
	timings->bt.pixelclock = new_timings->bt.pixelclock;

	bk_pr_debug("  %dx%d%s@%d %d:%d:%d:%d %d:%d:%d:%d %lld %s\n",
		bt->width, bt->height,bt->interlaced ? "I":"P",vFreq,
		bt->hfrontporch,bt->hsync,bt->hbackporch,hPeriod,
		bt->vfrontporch,bt->vsync,bt->vbackporch,vPeriod,
		bt->pixelclock,
		*double_clocked ? "x2" : " ");

	return 0;
}

static int tw8842_measure_read_start_value(struct tw8842_state *state, int input, struct tw8842_meas *meas)
{
    struct i2c_client *client = state->client;
    int measure_input;
    int ret;
    
    meas->valid = 0;

	if(state->is_dummy) {
		return 0;
	}

    if(tw8842_check_vdloss(state, input)) {
		pr_debug("%s input:%d VDLoss\n", __func__, measure_input);
		return 1;
	}
    measure_input = tw8842_convert_input_to_measure_src(input);
        
	tw8842_measure_init(state, measure_input);
	ret = tw8842_measure_start_wait(state, measure_input, 50);
	if (ret) {
		pr_debug("%s input:%d No Signal\n", __func__, measure_input);
		return 1;
	}

    meas->valid = 1;

    switch(measure_input) {
    case TW8842_MEASURE_SRC_DTVB:
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        WriteTW8842(client, 0xFF, 0x05);
        break;                
    }
    ReadTW8842WordInc(client, MEAS1_REG_HSTART_530, &meas->hStart);
    ReadTW8842WordInc(client, MEAS1_REG_VSTART_538, &meas->vStart);

    bk_pr_debug("meas input:%d hStart:%d vStart:%d\n",measure_input, meas->hStart,meas->vStart);
    
    return 0;
}


/**
 * wait field
 *
 * R01E[7:0] VDLoss
 * R908[0] STARTM
 * R923[7:0] VPeriod Low
 */
static int tw8842_wait_dtv_field(struct tw8842_state *state, int measure_input, int is_25fps)
{
	struct i2c_client *client = state->client;
    u8 bTemp;
    volatile u8 vbTemp;
    int ret;
    int i;
    
    if(state->is_dummy) {
        return 0;
    }

    //bk_pr_debug("%s %d %d\n",__func__,measure_input,is_25fps);

    /* check VDLoss */
    ret = tw8842_check_vdloss(state, state->tx.input);
    if(ret) {
	    bk_pr_err("Err %s VDLoss\n",__func__);
		return 0xFF;    
    }

    switch(measure_input) {
    case TW8842_MEASURE_SRC_DTVB:
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        WriteTW8842(client, 0xFF, 0x05);
        break;                
    }

    /* select measure source : for example TW8842_MEASURE_SRC_DTVA */
    bTemp = (measure_input << 4);
    bTemp |= 0x08; /* select Any */
    
	WriteTW8842(client, 0x08, bTemp | 0x01); /* STARTM */
	/* wait---max 100ms */
	for(i=0; i < 1000; i++) {
		ReadTW8842(client, 0x08, (u8 *)&vbTemp);
		vbTemp &= 0x01;
		if(vbTemp==0)
			break;
		usleep_range(100,200);
	}
	if(vbTemp & 0x01) {
	    bk_pr_err("Err %s STARTM\n",__func__); 
	    return 0xFF;
	}
    
    ReadTW8842(client, 0x23, &bTemp);
    if(is_25fps) { /* 312 or 313  = (2, 3, 19, 2, 3, 20)+288 */
        if((bTemp & 0x01) == 0) {
            /* 20.0ms skip one field */
            usleep_range(20000,21000); 
        }    
        usleep_range(10000,11000); /* 10.0ms skip */                
    }
    else { /* 262 or 263 = (4, 3, 15, 4, 3, 16) +240*/
        if(bTemp & 0x01) {
            /* 16.7ms skip one field */
            usleep_range(16600,16700); 
        }            
        usleep_range(8300,8400); /* 8.3ms skip */ 
    }

    /* BKNote: Do not use printk() until rcsi2_s_stream().
       It can hurt some delay logic! */
    return (bTemp & 0x01);
}

/**
 * print field
 *
 * R923[7:0] VPeriod Low
 *
 * BKNote: Do not use this function on the release version.
 *         If you add printk(), it can hurt the delay logic! 
 */
 #if 0
static void tw8842_print_dtv_field(struct tw8842_state *state, int measure_input, int test)
{
	struct i2c_client *client = state->client;
	u8 bTemp;

    if(state->is_dummy) {
        return;
    }    
    
    switch(measure_input) {
    case TW8842_MEASURE_SRC_DTVB:
    case TW8842_MEASURE_SRC_LVDSRX1:
    case TW8842_MEASURE_SRC_LVDSRX2:
        WriteTW8842(client, 0xFF, 0x09);
        break;
    default:
        WriteTW8842(client, 0xFF, 0x05);
        break;                
    }

    ReadTW8842(client, 0x23, &bTemp);
	bk_pr_debug("DTV Field:%d test:%d:%d\n",bTemp & 0x01, test & 0x01);      
}
#endif

/**
 * Reset MIPIRX
 *
 * R6D1[6] RESET_MIPIRX 1:Normal
 * R6D1[6]   MIPIRX Reset 0->1
 */
static int tw8842_mipirx_reset(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
	u8 bTemp;

	if(state->is_dummy) {
		return 0;
    }
    
    WriteTW8842(client, 0xFF, 0x06);
	ReadTW8842(client, 0xD1, &bTemp);
	WriteTW8842(client, 0xD1, bTemp & ~0x40);
	usleep_range(1000,2000); /* 1~2ms */		
	WriteTW8842(client, 0xD1, bTemp |  0x40);
	return 0;
}

/**
 * check format on mipirx
 *
 * R01E[1] MIPIRX VDLoss
 * R6CD[3:0]R6CE[7:0] PIC_HEIGHT
 * R6D5[7:0]R6D6[7:0] WC 2560=1280*2BPP, or 3840=1280*3BPP on 720P 
 * R6E0[0] 0:16bpp 1:24bpp
 */
static int tw8842_mipirx_check_format(struct tw8842_state *state, struct v4l2_subdev_format *sdformat)
{
    struct i2c_client *client = state->client;
    u16 wTemp;
	u8 bTemp;
    u8 is_24bit;
    int ret = 0;

	if(state->is_dummy) {
		return 0;
    }

    ret = tw8842_check_vdloss(state, TW8842_CSI2_MIPIRX_SINK);
    if(ret) {
	    bk_pr_debug("Err %s mipirx vdloss. Need set_format\n",__func__);
	    return 1;
    }
	
	WriteTW8842(client, 0xFF, 0x06);	
	ReadTW8842(client, 0xE0, &bTemp);
	is_24bit = bTemp & 0x01;
	if(is_24bit) {
	    if(sdformat->format.code != MEDIA_BUS_FMT_RGB888_1X24) {
	        bk_pr_debug("Err code!=RGB888_1X24. Need set_format\n");
	        ret = 2;
        }	        
	}
	else {
		if(sdformat->format.code != MEDIA_BUS_FMT_UYVY8_1X16) {
	        bk_pr_debug("Err code!=UYVY_1X16. Need set_format\n");
	        ret = 3;
        }	
	}

	ReadTW8842(client, 0xD5, &bTemp);
	wTemp = bTemp;	wTemp <<= 8;
	ReadTW8842(client, 0xD6, &bTemp);
	wTemp |= bTemp;
	if(is_24bit)
	    wTemp /= 3;
	else    
	    wTemp /= 2;
	if(wTemp != sdformat->format.width) {
        bk_pr_debug("Err width. Need set_format\n");
        ret = 4;
    }	
	ReadTW8842(client, 0xCD, &bTemp);
	bTemp &= 0x0F; wTemp = bTemp; wTemp <<= 8;
	ReadTW8842(client, 0xCE, &bTemp);
	wTemp |= bTemp;
	if(wTemp != sdformat->format.height) {
        bk_pr_debug("Err height. Need set_format\n");
        ret = 5;
    }
    
    if(ret==0) {
        bk_pr_debug("%s %dx%d is_24bit=%d\n",__func__,
            sdformat->format.width, sdformat->format.height,is_24bit);
    }
    
    return ret;
}

/**
 * setup mipirx
 *
 * input
 *  state->tx.lane
 *  sdformat->format.code
 *  sdformat->format.height
 *
 * R6C0[4:2] = 010b  MIPIRX mipi_lane
 * R6E2[7:0] VBack-porch
 *  480P:0x20, 720P:0x18 1080P:0x28
 * R6E3[7:0] DPHYRX pixel-clock-A divider. DPHYRX pixel-clock-B divider
 *  RGB24   1lane:0x36  2lane:0x1B 3lane:0x24 4lane:0x12
 *  UYVY    1lane:0x2D  2lane:0x24 ---------- 4lane:0x09
 
 
R6C0[4:2]   RX_LANE_NO
R6CC[1:0] R MIPIRX Status ReadOnly
R6CD[3:0] R Height high
R6CE[7:0] R Height low.
R6D2[]    R MIPIRX Status ReadOnly
            [5:0]   DTYPE   0x1E:UYVY   0x24:RGB24
R6D3[]    R Frame number high 
R6D4[]    R Frame number Low
R6D5[]    R WC high
R6D6[]    R WC low  0xA00=2560=1280x2 on UYVY. 0xF00=3840=1280x3 on RGB24.

R6E0[0]     1 = No 16 bit to 24bit conversion
            0:On UYVY. 1:On RGB24              

R6E2[7:0] VBack-porch
            480P:0x20, 720P:0x18 1080P:0x28
R6E3[7:0] DPHYRX pixel-clock-A divider. DPHYRX pixel-clock-B divider
  RGB24   1lane:0x36  2lane:0x1B 3lane:0x24 4lane:0x12
  UYVY    1lane:0x2D  2lane:0x24 ---------- 4lane:0x09

R6E4[]      DPHY termination
.....       720P_UYVY   0x47    480P_RGB/UYVY=0x67
R6E9[]
-----------------------------------------------------------------------------------------
struct reg_value DTVA_MIPIRX_720P60_16TO_2Lane[]={ //c 88,
{0xFF,0x00},
    {0x06,0x03},    default
    {0x0A,0x03},    R00A[3] 0:MIPIRX 1:DTV
                    R00A[1:0] En DTVB(TTL) for share LVDSRX1/2 & DTVB pins.
{0xFF,0x06},
    {0xC0,0x08},    R6C0[6]
                    R6C0[4:2] RX_LANE
    {0xC1,0x00},    default
    {0xC2,0xA2},    default
    {0xC3,0xD0},    default
    {0xC4,0x00},    def:1E  test pattern
    {0xC5,0x1E},    def:00  test pattern
    {0xC6,0x06},    default
    {0xC7,0x72},    default
    {0xC8,0x05},    default
    {0xC9,0x00},    default
    {0xCA,0x00},    default
    {0xCB,0x00},    default
    {0xCC,0x00},    R 
    {0xCD,0x02},    R Height high
    {0xCE,0xD0},    R Height low
    {0xCF,0x00},    R 
    {0xD0,0x00},    R 
    {0xD1,0xD7},    def:40
    {0xD2,0x1E},    R   [5:0]   DTYPE   0x1E:UYVY   0x24:RGB24
    {0xD3,0x09},    R
    {0xD4,0xE6},    R
    {0xD5,0x0A},    R
    {0xD6,0x00},    R
    {0xD7,0x00},    R
    {0xD8,0x00},    ECC error
    {0xD9,0x00},    R
    {0xDA,0x00},    CRC error
    {0xDC,0x00},    default
    {0xDD,0x10},    default
    {0xDE,0x00},    Pattern Generator
    {0xDF,0x80},    Pattern Generator
    {0xE0,0xE2},    R6E0[0]     1 = No 16 bit to 24bit conversion
    {0xE2,0x08},    VBackPorch
    {0xE3,0x24},    CLK divider
    {0xE4,0x47},    termination. 480P:0x67 other:0x47
    {0xE5,0x47},    termination
    {0xE6,0x47},    termination
    {0xE7,0x47},    termination
    {0xE8,0x47},    termination
    {0xE9,0x47},    termination 
    {0xEA,0x00},    PowerDown
    {0xEB,0x00},    En ULPS
    {0xEC,0xC0},    Continous Clock
    {0xED,0x00},    default
    {0xEE,0x00},    default
    {0xEF,0x00},    default
    {0xF0,0x00},    default
    {0xF1,0x15},    VSync Gen even
    {0xF2,0x00}     VSync Gen odd
}; //..2-lane_528x216
 *
 */
static int tw8842_setup_mipirx_regs(struct tw8842_state *state,struct v4l2_subdev_format *sdformat)
{
    struct i2c_client *client = state->client;
    u8 bTemp;
    u8 bTemp_org;
    u8 reg;
#if 1 //Errta #SW3
    unsigned int tx_lane;


    if(state->tx.lane==4 
    && sdformat->format.width == 1920
    && sdformat->format.height == 1080
    && sdformat->format.code == MEDIA_BUS_FMT_UYVY8_1X16) {
    	tx_lane = 2;
    }
    else if(state->tx.lane==4 
    && sdformat->format.width == 1280
    && sdformat->format.height == 720
    && sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) {
    	tx_lane = 2;
    }
    else {
    	tx_lane = state->tx.lane;
    }
#endif
	if(state->is_dummy) {
		return 0;
    }
    
    WriteTW8842(client, 0xFF, 0x00);
    ReadTW8842(client, 0x0A, &bTemp_org);
    WriteTW8842(client, 0x0A, 0x03);
    if(bTemp_org != 0x03) {
        bk_pr_debug("Debug %s update R00A %x->%x En MIPIRX, En DTVB(TTL)\n",__func__,bTemp_org,0x03);
    }    

    
	WriteTW8842(client, 0xFF, 0x06);
	ReadTW8842(client, 0xC0, &bTemp); 
	bTemp_org = bTemp;
	bTemp &= ~0x1C;
	bTemp &= ~0x20; /* Disable TTL pad or Enable MIPI pad */
#if 1 //Errta #SW3
	bTemp |= (tx_lane << 2);
#else	
	bTemp |= (state->tx.lane << 2);
#endif	
	WriteTW8842(client, 0xC0, bTemp);
	if(bTemp_org != bTemp) {
	    bk_pr_debug("Debug %s update R6C0 %x->%x mipi_lane\n",__func__,bTemp_org,bTemp);
	}

    ReadTW8842(client, 0xD1, &bTemp_org);
    WriteTW8842(client, 0xD1, 0xD7);
    if(bTemp_org != 0xD7) {
        bk_pr_debug("Debug %s update R6D1 %x->%x EnDPHY,AutoVActive\n",__func__,bTemp_org,0xD7);
    }    

    if(sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) {
        bTemp = 0xE3;
    }
    else {
        bTemp = 0xE2;
    }
    ReadTW8842(client, 0xE0, &bTemp_org);
    WriteTW8842(client, 0xE0, bTemp);
    if(bTemp_org != bTemp) {
        bk_pr_debug("Debug %s update R6E0 %x->%x 24bit\n",__func__,bTemp_org,bTemp);
    }

    bTemp = 0;
	if(sdformat->format.height == 480)
		bTemp = 0x20;
	if(sdformat->format.height == 720)
		bTemp = 0x18;
	if(sdformat->format.height == 1080)
		bTemp = 0x28;
    if(bTemp) {
        ReadTW8842(client, 0xE2, &bTemp_org);
        WriteTW8842(client, 0xE2, bTemp);
	    if(bTemp_org != bTemp) {
	        bk_pr_debug("Debug %s update R6E2 %x->%x vBackPorch\n",__func__,bTemp_org,bTemp);
	    }
    }

	bTemp = 0;
	if(sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24) {
#if 1 //Errta #SW3
		switch(tx_lane) {
#else
		switch(state->tx.lane) {
#endif
		case 1: bTemp = 0x36;	break;
		case 2: bTemp = 0x1B;	break;
		case 3:	bTemp = 0x24;	break;
		case 4: bTemp = 0x12;	break;
		default: 
		    bk_pr_err("Err %s Invalid tx.lane on RGB\n",__func__);
		    return 1;
		}
	}
	else {
#if 1 //Errta #SW3
		switch(tx_lane) {
#else
		switch(state->tx.lane) {
#endif
		case 1:	bTemp = 0x2d; break;
		case 2:	bTemp = 0x24; break;
		case 4:	bTemp = 0x09; break;
		default:
		    bk_pr_err("Err %s Invalid tx.lane on UYVY\n",__func__);
		    return 1;
		}
	}
	ReadTW8842(client, 0xE3, &bTemp_org);
	WriteTW8842(client, 0xE3, bTemp);
	if(bTemp_org != bTemp) {
	    bk_pr_debug("Debug %s update R6E3 %x->%x pixel_clk_div\n",__func__,bTemp_org,bTemp);
	}


    if(sdformat->format.height < 720)
		bTemp = 0x67;
    else		
		bTemp = 0x47;
    ReadTW8842(client, 0xE4, &bTemp_org);    
    for(reg=0xE4; reg <= 0xE9; reg++) {
        WriteTW8842(client, reg, bTemp);
    }
    if(bTemp_org != bTemp) {
	    bk_pr_debug("Debug %s update R6E4~R6E9 %x->%x termination\n",__func__,bTemp_org,bTemp);
	}
    
 
    ReadTW8842(client, 0xEA, &bTemp_org);
    WriteTW8842(client, 0xEA, 0x00);
    if(bTemp_org != 0x00) {
        bk_pr_debug("Debug %s update R6EA %x->%x PowerDown\n",__func__,bTemp_org,0x00);
    }    
    
    ReadTW8842(client, 0xEB, &bTemp_org);
    WriteTW8842(client, 0xEB, 0x00);
    if(bTemp_org != 0x00) {
        bk_pr_debug("Debug %s update R6EB %x->%x En ULPS\n",__func__,bTemp_org,0x00);
    }    
    
      
    ReadTW8842(client, 0xEC, &bTemp_org);
    WriteTW8842(client, 0xEC, 0xC0);
    if(bTemp_org != 0xC0) {
        bk_pr_debug("Debug %s update R6EC %x->%x Continous Clock\n",__func__,bTemp_org,0xC0);
    }    
      
    ReadTW8842(client, 0xF1, &bTemp_org);
    WriteTW8842(client, 0xF1, 0x15);
    if(bTemp_org != 0x15) {
        bk_pr_debug("Debug %s update R6F1 %x->%x VSync Gen even\n",__func__,bTemp_org,0x15);
    }    
      
    ReadTW8842(client, 0xF2, &bTemp_org);
    WriteTW8842(client, 0xF2, 0x00);
    if(bTemp_org != 0x00) {
        bk_pr_debug("Debug %s update R6F2 %x->%x VSync Gen odd\n",__func__,bTemp_org,0x00);
    }    

    
    return 0;
}

/**
 * Read format.code
 *
 * R053[3:0] DTVA input format
 */
static u32 tw8842_dtva_get_format_code(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

	if(state->is_dummy) {
		return 0;
    }			    
    
	WriteTW8842(client, 0xFF, 0x00);
	ReadTW8842(client, 0x53, &bTemp);
	bTemp &= 0x0F;
	switch(bTemp) {
	case 5:
		return MEDIA_BUS_FMT_RGB888_1X24;
	case 3:
		return MEDIA_BUS_FMT_UYVY8_1X16;
	case 2:
		return MEDIA_BUS_FMT_UYVY8_2X8;
	default:
	    break;
	}
	return 0;
}

/**
 * check code,width,height and VDLoss
 */
static int tw8842_dtva_check_format(struct tw8842_state *state, struct v4l2_subdev_format *sdformat)
{
    u16 media_bus_fmt;
    int ret;

	if(state->is_dummy) {
		return 0;
    }
    ret = tw8842_check_vdloss(state, TW8842_CSI2_DTVA_SINK);
    if(ret) {
	    bk_pr_debug("Err %s dtva vdloss. Need set_format\n",__func__);
	    return 1;
    }

    media_bus_fmt = tw8842_dtva_get_format_code(state);
    if(media_bus_fmt==0) {
        bk_pr_debug("Err %s Invalid media_bus_fmt\n",__func__);
        return -EINVAL;
    }        
    if(media_bus_fmt != sdformat->format.code) {
        bk_pr_debug("Err %s Incorrect media_bus_fmt %x->%x. Need set_format\n",
            __func__,
            sdformat->format.code,
            media_bus_fmt);
        return 1;    
    }

    return 0;
}

/**
 * Read format.code
 *
 * R0B3[3:0] DTVB input format
 */
static u32 tw8842_dtvb_get_format_code(struct tw8842_state *state)
{
    struct i2c_client *client = state->client;
    u8 bTemp;

	if(state->is_dummy) {
		return 0;
    }			    
    
	WriteTW8842(client, 0xFF, 0x00);
	ReadTW8842(client, 0xB3, &bTemp);
	bTemp &= 0x0F;
	switch(bTemp) {
	case 5:
		return MEDIA_BUS_FMT_RGB888_1X24;
	case 3:
		return MEDIA_BUS_FMT_UYVY8_1X16;
	case 2:
		return MEDIA_BUS_FMT_UYVY8_2X8;
	default:
	    break;
	}
	return 0;
}

/**
 * check code,width,height and VDLoss
 */
static int tw8842_dtvb_check_format(struct tw8842_state *state, struct v4l2_subdev_format *sdformat)
{
    u16 media_bus_fmt;
    int ret;
    
	if(state->is_dummy) {
		return 0;
    }

    ret = tw8842_check_vdloss(state, TW8842_CSI2_DTVB_SINK);
    if(ret) {
	    bk_pr_debug("Err %s dtvb vdloss. Need set_format\n",__func__);
	    return 1;
    }

    media_bus_fmt = tw8842_dtvb_get_format_code(state);
    if(media_bus_fmt==0) {
        bk_pr_debug("Err %s Invalid media_bus_fmt\n",__func__);
        return -EINVAL;
    }        
    if(media_bus_fmt != sdformat->format.code) {
        bk_pr_debug("Err %s Incorrect media_bus_fmt %x->%x. Need set_format\n",
            __func__,
            sdformat->format.code,
            media_bus_fmt);
        return 1;    
    }

    return 0;
}

static int tw8842_lvdsrx1_check_format(struct tw8842_state *state, struct v4l2_subdev_format *sdformat)
{
    int ret;

	if(state->is_dummy) {
		return 0;
    }

    ret = tw8842_check_vdloss(state, TW8842_CSI2_LVDSRX1_SINK);
    if(ret) {
	    bk_pr_debug("Err %s lvdsrx1 vdloss. Need set_format\n",__func__);
	    return 1;
    }

    return 0;
}

static int tw8842_lvdsrx2_check_format(struct tw8842_state *state, struct v4l2_subdev_format *sdformat)
{
    int ret;

	if(state->is_dummy) {
		return 0;
    }

    ret = tw8842_check_vdloss(state, TW8842_CSI2_LVDSRX2_SINK);
    if(ret) {
	    bk_pr_debug("Err %s lvdsrx2 vdloss. Need set_format\n",__func__);
	    return 1;
    }
    
    return 0;
}



/* -----------------------------------------------------------------------------
 * DTV 
 */

#define TW8842_DTV_MIN_WIDTH		640
#define TW8842_DTV_MIN_HEIGHT		480
#define TW8842_DTV_MAX_WIDTH		1920
#define TW8842_DTV_MAX_HEIGHT		1200

/* V4L2_DV_BT_CEA_720X480I59_94 - 0.5 MHz */
#define TW8842_DTV_MIN_PIXELCLOCK	13000000
/* V4L2_DV_BT_DMT_1600X1200P60 */
#define TW8842_DTV_MAX_PIXELCLOCK	162000000

static const struct v4l2_dv_timings_cap tw8842_dtv_timings_cap = {
	.type = V4L2_DV_BT_656_1120,
	/* keep this initialization for compatibility with GCC < 4.4.6 */
	.reserved = { 0 },

	V4L2_INIT_BT_TIMINGS(TW8842_DTV_MIN_WIDTH, TW8842_DTV_MAX_WIDTH,
			     TW8842_DTV_MIN_HEIGHT, TW8842_DTV_MAX_HEIGHT,
			     TW8842_DTV_MIN_PIXELCLOCK,
			     TW8842_DTV_MAX_PIXELCLOCK,
			     V4L2_DV_BT_STD_CEA861 | V4L2_DV_BT_STD_DMT,
			     V4L2_DV_BT_CAP_PROGRESSIVE)
};



#if 0 //removed to support 720P59.54.
/**
 * fill rough dv_timings.
 * 
 */
static void tw8842_fill_optional_dv_timings(struct v4l2_dv_timings *timings)
{
	v4l2_find_dv_timings_cap(timings, &tw8842_dtv_timings_cap,
				 250000, NULL, NULL);
}
#endif


/**
 *
 */
static int tw8842_dtv_check_video_timings(struct tw8842_state *state,
					  const struct v4l2_dv_timings *timings)
{
	const struct tw8842_dtv_video_standards *stds =
		tw8842_dtv_video_standards;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(tw8842_dtv_video_standards); i++) {
		if (v4l2_match_dv_timings(timings, &stds[i].timings, 250000, false) == true) {
		    break;
        }
	}


	if (i >= ARRAY_SIZE(tw8842_dtv_video_standards)) {
		bk_pr_err("%s %dx%d%s pol:%x %lluHz %d:%d:%d %d:%d:%d\n", 
			__func__,
			timings->bt.width,timings->bt.height,
			timings->bt.interlaced ? "I":"P", 
			timings->bt.polarities,
			timings->bt.pixelclock,
			
			timings->bt.hfrontporch,
			timings->bt.hsync,
			timings->bt.hbackporch,
			
			timings->bt.vfrontporch,
			timings->bt.vsync,
			timings->bt.vbackporch);
	
		return -EINVAL;
    }
	return 0;
}

/* -----------------------------------------------------------------------------
 * common
 */

/**
 *
 */
static int tw8842_dtv_g_pixelaspect(struct v4l2_subdev *sd,
				      struct v4l2_fract *aspect)
{
	aspect->numerator = 9;
	aspect->denominator = 16;

	return 0;
}

#if 0
static bool tw8842_dtv_check_dv_timings(const struct v4l2_dv_timings *timings,
					  void *hdl)
{
	const struct tw8842_dtv_video_standards *stds =
		tw8842_dtv_video_standards;
	unsigned int i;

	for (i = 0; stds[i].timings.bt.width; i++)
		if (v4l2_match_dv_timings(timings, &stds[i].timings, 0, false))
			return true;

	return false;
}
#endif

/**
 * @see enum_dv_timings VIDIOC_ENUM_DV_TIMINGS
 *
 * v4l2-ctl -d /dev/v4l-subdev4 --list-dv-timings 1
 */
#if 0 
If use,
	return v4l2_enum_dv_timings_cap(timings, &tw8842_dtv_timings_cap,
					tw8842_dtv_check_dv_timings, NULL);
index0  640x480P
index1  720x480P   27MHz 59.94fps
index2  720x567P   27MHz 50fps
index3  1280x720P  59.4MHz 24fps
index4  1280x720P  74.25MHz 25fps
index5  1280x720P  74.25MHz 30fps
index6  1280x720P  74.25MHz 50fps
index7  1280x720P  74.25MHz 60fps
index8  1920x1080P 74.25MHz 24fps
index9  1920x1080P 74.25MHz 25fps
index10 1920x1080P 74.25MHz 30fps
index11 1920x1080P 148.5MHz 50fps
index12 1920x1080P 148.5MHz 60fps
#endif

static int tw8842_dtv_enum_dv_timings(struct v4l2_subdev *sd,
					struct v4l2_enum_dv_timings *timings)
{
	int index = timings->index;
	if(index >= TW8842_DTV_VIDEO_ID_MAX)
		return -EINVAL;

	timings->timings = tw8842_dtv_video_standards[index].timings;
	return 0;					
}

static int tw8842_dtv_dv_timings_cap(struct v4l2_subdev *sd,
				       struct v4l2_dv_timings_cap *cap)
{
	*cap = tw8842_dtv_timings_cap;
	return 0;
}


//=======================================================
// MIPIRX
//=======================================================

/**
 * @see g_input_status
 *
 */
static int tw8842_mipirx_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);
	int ret;

	if(state->is_dummy) {
	    *status = 0;
	    return 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8842_check_vdloss(state, TW8842_CSI2_MIPIRX_SINK);
	if(ret) {
	    *status = V4L2_IN_ST_NO_SIGNAL;
	}
	else {
        tw8842_measure_init(state, TW8842_MEASURE_SRC_MIPIRX);
        ret = tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_MIPIRX, 50);
        *status = ret ? V4L2_IN_ST_NO_SIGNAL : 0;
    }        
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see s_stream
 *
 */
static int tw8842_mipirx_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);
	int ret;
	int test=0;

	bk_pr_debug("%s enable:%d\n", __func__, enable);

	mutex_lock(&state->mutex);

	rx->streaming = enable;

	//Co-work with a patch on rcar_csi2_s_stream()
	if(enable)
		if(rx->timings.bt.interlaced)
			test = tw8842_wait_dtv_field(state, TW8842_MEASURE_SRC_MIPIRX, 
			    rx->fi.interval.denominator == 2500 ? 1:0);

	//ret=tw8842_mipi_power(state, enable);
	if(enable) {
	    //tw8842_wait_1_frame(state, &rx->fi); 
		ret = tw8842_mipi_check_MipiOn(state);
		if(ret) {
			pr_err("ERROR on %s MIPI_ON failed\n",__func__);
			ret = -1;
		}
        //BKNote: Do not add prink on the release version
		//if(rx->timings.bt.interlaced) {
		//    tw8842_print_dtv_field(state, TW8842_MEASURE_SRC_MIPIRX, test);
        //}
	}

	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @see g_frame_interval    VIDIOC_SUBDEV_G_FRAME_INTERVAL
 *
 * command
 *	v4l2-ctl -d /dev/v4l-subdev2 --get-subdev-fps 1
 */
static int tw8842_mipirx_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_mipirx *dtv = tw8842_sd_to_mipirx(sd);    
    
	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}
	
    tw8842_convert_fps_from_internal100(fi, &dtv->fi);  
	bk_pr_debug("In %s @%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator);

	return 0;
}
/**
 * @see s_frame_interval    VIDIOC_SUBDEV_S_FRAME_INTERVAL
 *
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev2 --set-subdev-fps pad=1,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev2 --set-subdev-fps pad=1,fps=59.94
 *
 *  or use @numerator/denominator on s_format
 *  For example, 
 *      media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
 *  In this case, ignore set_format routine.    
 */
static int tw8842_mipirx_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_mipirx *dtv = tw8842_sd_to_mipirx(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_to_internal100(&dtv->fi, fi);
	bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator,
		dtv->fi.interval.numerator,
		dtv->fi.interval.denominator);
	return 0;
}


/**
 * @see s_dv_timings    VIDIOC_S_DV_TIMINGS
 *
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev2 --set-dv-bt-timings index=[0..9]
 *
 *  to get index, use
 *      v4l2-ctl -d /dev/v4l-subdev2 --list-dv-timings 1
 */
static int tw8842_mipirx_s_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);
	int ret;

	if (!timings)
		return -EINVAL;

	if (v4l2_match_dv_timings(&rx->timings, timings, 0, false)) {
		bk_pr_debug("%s match\n",__func__);
		rx->s_dv_timings = 1;
		return 0;
	}

	if (!v4l2_valid_dv_timings(timings, &tw8842_dtv_timings_cap,
				   NULL, NULL)) {
        bk_pr_err("%s:%d exit\n",__func__,__LINE__);				   
		return -ERANGE;
    }    

	ret = tw8842_dtv_check_video_timings(state, timings);
	if (ret)
		return ret;

	mutex_lock(&state->mutex);
	rx->timings = *timings;
    rx->s_dv_timings = 1;
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @g_dv_timings    VIDIOC_G_DV_TIMINGS
 *
 * command: 
 *  v4l2-ctl -d /dev/v4l-subdev2 --get-dv-timings
 *
 */
static int tw8842_mipirx_g_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);

	mutex_lock(&state->mutex);
	*timings = rx->timings;
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see query_dv_timings  VIDIOC_QUERY_DV_TIMINGS
 *
 * command
 *   v4l2-ctl -d /dev/v4l-subdev2 --query-dv-timings
 *
 * Note: Do not update rx->timings
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev2 --set-dv-bt-timings query	
 */
static int tw8842_mipirx_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);
	u8 double_clock;
	int ret;

	pr_debug("In %s\n", __func__);

	if (!timings)
		return -EINVAL;

	if(state->is_dummy) {
		ret = tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_MIPIRX_SINK, timings);
		return ret;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	if(tw8842_check_vdloss(state, TW8842_CSI2_MIPIRX_SINK)) {
		pr_debug("%s VDLoss\n", __func__);
		return -ENOLINK;
	}

	tw8842_measure_init(state, TW8842_MEASURE_SRC_MIPIRX);
	if (tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_MIPIRX, 50)) {
		pr_debug("%s No Signal\n", __func__);
		return -ENOLINK;
	}

	timings->type = V4L2_DV_BT_656_1120;
	rx->double_clocked = 0;
	double_clock=0;
	/* update timings */
	tw8842_measure_read(state, TW8842_MEASURE_SRC_MIPIRX, timings, &double_clock);
	if(double_clock)
		rx->double_clocked =1;

	return 0;
}



static const struct v4l2_subdev_video_ops tw8842_video_ops_mipirx = {
	.g_input_status = tw8842_mipirx_g_input_status,
	.s_stream = tw8842_mipirx_s_stream,
	.g_pixelaspect = tw8842_dtv_g_pixelaspect,	/*common*/
    .g_frame_interval = tw8842_mipirx_g_frame_interval,
    .s_frame_interval = tw8842_mipirx_s_frame_interval,
	.s_dv_timings = tw8842_mipirx_s_dv_timings,
	.g_dv_timings = tw8842_mipirx_g_dv_timings,
	.query_dv_timings = tw8842_mipirx_query_dv_timings,
};

/**
 * @see enum_mbus_code
 */
static int tw8842_mipirx_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_pad_config *cfg,
				  struct v4l2_subdev_mbus_code_enum *code)
{
	bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
		__func__, code->pad, code->index, code->code, code->which);

    switch(code->index) {
    case 0: code->code = MEDIA_BUS_FMT_RGB888_1X24; break;
    case 1: code->code = MEDIA_BUS_FMT_UYVY8_1X16; break;
    default:
		return -EINVAL;
    }			
    
	return 0;
}


/**
 * @see get_fmt
 *
 * Command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 mipirx':0"
 *  media-ctl --get-v4l2 "'tw8842 4-0044 mipirx':1"
 *
 * If pad is 0, it reads sil9135, tc3587 and mipirx.
 *
 */
static int tw8842_mipirx_get_format(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_format *sdformat)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);
	struct v4l2_mbus_framefmt *mbusformat;
	int ret;

	pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 		

	if (sdformat->pad == TW8842_MIPIRX_SINK) {
		if(state->is_dummy) {
			return 0;
        }

        ret = sil9135_get_format(state, DAUGHTER_CARD_A, sdformat);
        if(ret) {
            bk_pr_debug("Err %s sil9135_get_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }

        ret = tc3587_get_format_readonly(state);
        if(ret) {
            bk_pr_debug("Err %s tc3587_get_format_readonly\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }
        
		ret = tw8842_mipirx_check_format(state, sdformat);
		if(ret) {
            bk_pr_debug("Err %s tw8842_mipirx_check_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }

		return 0;
	}


	if (sdformat->pad != TW8842_MIPIRX_CSI2_SOURCE)
		return -EINVAL;
		
	sdformat->format = rx->format;

	return 0;
}

/**
 * propagete mipirx to tx
 */
static int tw8842_mipirx_propagate_to_csi2(struct tw8842_mipirx *dtv)
{
    struct tw8842_state *state = tw8842_mipirx_to_state(dtv);
	struct tw8842_csi2 *tx = &state->tx;
	struct v4l2_subdev *sd = &tx->sd;
	
    tx->format  = dtv->format;
	tx->timings = dtv->timings;  
	tx->fi      = dtv->fi;
	tx->meas    = dtv->meas;

    tw8842_print_dtv_info("propagate",state,&tx->format,&tx->timings,&tx->fi);

	return tw8842_csi2_set_pixelrate(sd, tx->timings.bt.pixelclock);
}

/**
 * @see set_fmt
 *
 * command
 *  media-ctl -V "'tw8842 4-0044 mipirx':0 [fmt:RGB888_1X24/1280x720 field:none]"
 *  media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:RGB888_1X24/1280x720 field:none]"
 *
 * if pad is 0, it updates SIL9135, TC3587 and MIPIRX. 
 *
 * if you executed tw8842_mipirx_s_dv_timings(), it using rx->timings.bt.
 * else, it uses rx->format and rx->fi(fps) to find out rx->timings.bt.
 * If it successed, it updates the scaler(1080P Panel), and propagete info to tx.
 *
 * If you using @n/d notation on media-ctl command,
 *  the media-ctl executes set_fmt first, and then executes s_frame_interval.
 * So, execute twice. For example
 *      media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *      media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:RGB888_1X24/1280x720 field:none]"
 *
 */	    
static int tw8842_mipirx_set_format(struct v4l2_subdev *sd,
				      struct v4l2_subdev_pad_config *cfg,
				      struct v4l2_subdev_format *sdformat)
{
	struct tw8842_mipirx *rx = tw8842_sd_to_mipirx(sd);
	struct tw8842_state *state = tw8842_mipirx_to_state(rx);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_dv_timings timings;
	struct v4l2_bt_timings *bt;
	int sd_p, bt_p;
	int ret;
	
	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_debug("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		pr_debug("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code,
			sdformat->format.field);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}


	if (sdformat->pad == TW8842_MIPIRX_SINK) {
        /* update SIL9135, TC3587 and MIPIRX */
		if(state->is_dummy) {
			return 0;
        }			
        
        ret = tw8842_init_sil9135(state, DAUGHTER_CARD_A, 
            sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? 
		        SIL9135_MODE_RGB24 : SIL9135_MODE_YUV16);
        if(ret) {
            bk_pr_debug("%s tw8842_init_sil9135 ret:%d\n", __func__, ret);
            return 0;        
        }
        ret = tw8842_wait_sil9135_format(state, DAUGHTER_CARD_A, &sdformat->format);
        
        ret = tw8842_setup_tc3587_regs(state, sdformat);
        if(ret) {
            bk_pr_debug("%s tw8842_setup_tc3587_regs ret:%d\n", __func__, ret);
            return 0;        
        }

        ret = tw8842_setup_mipirx_regs(state, sdformat);
	    if(ret) {
	        bk_pr_err("Err tw8842_setup_mipirx_regs.\n");
	    }
	     
		tw8842_mipirx_reset(state);
	    ret = tw8842_check_vdloss_wait(state,TW8842_CSI2_MIPIRX_SINK, 333);
	    if(ret) {
   	        bk_pr_err("tw8842_check_vdloss_wait(,TW8842_CSI2_MIPIRX_SINK,) failed..\n");
	    } 
	    	    
		return 0;
	}

	if (sdformat->pad != TW8842_MIPIRX_CSI2_SOURCE)
		return -EINVAL;

	if(rx->format.width != sdformat->format.width
	|| rx->format.height != sdformat->format.height
	|| rx->format.code != sdformat->format.code
	|| rx->format.field != sdformat->format.field)
		bk_pr_debug("%s Update %dx%d%s -> %dx%d%s\n",
			__func__,
			rx->format.width, rx->format.height,
			rx->format.field==V4L2_FIELD_NONE ? "P":"I",
			sdformat->format.width, sdformat->format.height,
			sdformat->format.field==V4L2_FIELD_NONE ? "P":"I");

    rx->format = sdformat->format; /* save */
    
    if(sdformat->format.field == V4L2_FIELD_INTERLACED 
    || sdformat->format.field == V4L2_FIELD_ALTERNATE) {
        if(sdformat->format.width==1440) {  
            rx->double_clocked =1;
            rx->format.width = 720;
        }            
    }        

	if(rx->s_dv_timings) {
		rx->s_dv_timings = 0;
		/*Note: use rx->timings that updated on s_dv_timings() */
		bk_pr_debug("%s Note rx->s_dv_timings. %lldHz\n",__func__,rx->timings.bt.pixelclock);
		
        bt = &rx->timings.bt;
        sd_p = rx->format.field == V4L2_FIELD_NONE ? 1 : 0;
        bt_p = bt->interlaced ? 0 : 1;
			
	    if(rx->format.width != bt->width
	    || rx->format.height != bt->height
	    || sd_p != bt_p)
		    bk_pr_debug("Warning %s Conflict %dx%d%s <-> bt:%dx%d%s\n",
			    __func__,
			    rx->format.width, rx->format.height, sd_p ? "P":"I",
			    bt->width, bt->height, bt_p ? "P":"I");
	}
	else {
		ret=tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_MIPIRX_SINK, &timings);	
		if(ret) {
			bk_pr_debug("Debug %s fail raa279972_ahd_fill_dv_timings_dummy\n",__func__);
			rx->timings = timings;			
			/* Note: 
			   media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
			   On the upper command, media-ctl executes set_format first, 
			   and then execute s_frame_interval when set_format() has return 0. 
			   Return 0 for the future action, ex, s_frame_interval */
			return 0; 
		}		
		rx->timings = timings; /* save */
	}

    tw8842_measure_read_start_value(state, TW8842_CSI2_MIPIRX_SINK, &rx->meas);
	tw8842_setup_scaler_regs(state, TW8842_CSI2_MIPIRX_SINK);
	tw8842_mipirx_propagate_to_csi2(rx);

	return 0;
}

static const struct v4l2_subdev_pad_ops tw8842_pad_ops_mipirx = {
	.enum_mbus_code = tw8842_mipirx_enum_mbus_code,
	.get_fmt = tw8842_mipirx_get_format,
	.set_fmt = tw8842_mipirx_set_format,
	.dv_timings_cap = tw8842_dtv_dv_timings_cap,	/*common*/
	.enum_dv_timings = tw8842_dtv_enum_dv_timings,	/*common*/
};


static const struct v4l2_subdev_ops tw8842_mipirx_ops = {
	.video = &tw8842_video_ops_mipirx,
	.pad = &tw8842_pad_ops_mipirx,
};


int tw8842_mipirx_init(struct tw8842_state *state, struct tw8842_mipirx *rx)
{
	static const struct v4l2_dv_timings cea1280x720 =
		V4L2_DV_BT_CEA_1280X720P60;
	int ret;

	rx->timings = cea1280x720;
	rx->format.width = rx->timings.bt.width;
	rx->format.height = rx->timings.bt.height;
	rx->format.code = MEDIA_BUS_FMT_UYVY8_1X16;
	rx->format.field = V4L2_FIELD_NONE;
	rx->format.colorspace = V4L2_COLORSPACE_REC709;
	rx->aspect_ratio.numerator = 16;
	rx->aspect_ratio.denominator = 9;
    rx->fi.interval.numerator = 1;
	rx->fi.interval.denominator = 60;
	rx->s_dv_timings = 0;
	rx->double_clocked = 0;
	rx->streaming = false;

	tw8842_subdev_init(&rx->sd, state, &tw8842_mipirx_ops,
			    MEDIA_ENT_F_UNKNOWN, "mipirx");
	pr_err("%s %s\n",__func__, rx->sd.name); 

	/* Register internal ops for incremental subdev registration */
	rx->pads[TW8842_MIPIRX_SINK].flags = MEDIA_PAD_FL_SINK;
	rx->pads[TW8842_MIPIRX_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&rx->sd.entity, 
			TW8842_MIPIRX_NR_PADS, rx->pads);
	if (ret) {
        pr_err("RX media_entity_pads_init\n");
		return ret;
    }

	pr_debug("In %s success!\n",__func__);
	
	return 0;
}

void tw8842_mipirx_cleanup(struct tw8842_mipirx *rx)
{
	v4l2_async_unregister_subdev(&rx->sd);
	media_entity_cleanup(&rx->sd.entity);
	v4l2_ctrl_handler_free(&rx->ctrl_hdl);
}


//=======================================================
// DTVA
//=======================================================


/**
 * @see g_input_status
 *
 */
static int tw8842_dtva_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	int ret;

	if(state->is_dummy) {
	    *status = 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8842_check_vdloss(state, TW8842_CSI2_DTVA_SINK);
	if(ret) {
	    *status = V4L2_IN_ST_NO_SIGNAL;
	}	
	else {
	    tw8842_measure_init(state, TW8842_MEASURE_SRC_DTVA);
	    ret = tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_DTVA, 50);
	    *status = ret ? V4L2_IN_ST_NO_SIGNAL : 0;
	}
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see s_stream
 *
 */
static int tw8842_dtva_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	int ret;
	int test=0;

	bk_pr_debug("%s enable:%d\n", __func__, enable);

	mutex_lock(&state->mutex);

	dtv->streaming = enable;

	/* Co-work with a patch on rcar_csi2_s_stream() */
	if(enable)
		if(dtv->timings.bt.interlaced)
			test = tw8842_wait_dtv_field(state, TW8842_MEASURE_SRC_DTVA, 
			    dtv->fi.interval.denominator == 2500 ? 1:0);

	//ret=tw8842_mipi_power(state, enable);
	if(enable) {
	    //tw8842_wait_1_frame(state, &dtv->fi);
		ret = tw8842_mipi_check_MipiOn(state);
		if(ret) {
			pr_err("ERROR on %s MIPI_ON failed\n",__func__);
			ret = -1;
		}
        //BKNote: Do not add prink on the release version
		//if(dtv->timings.bt.interlaced) {
		//    tw8842_print_dtv_field(state, TW8842_MEASURE_SRC_DTVA, test);
        //}		
	}

	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @see g_frame_interval    VIDIOC_SUBDEV_G_FRAME_INTERVAL
 *
 * command
 *	v4l2-ctl -d /dev/v4l-subdev3 --get-subdev-fps 1
 */
static int tw8842_dtva_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_from_internal100(fi, &dtv->fi);
	bk_pr_debug("In %s @%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator);

	return 0;
}

/**
 * @see s_frame_interval    VIDIOC_SUBDEV_S_FRAME_INTERVAL
 *
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev3 --set-subdev-fps pad=1,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev3 --set-subdev-fps pad=1,fps=59.94
 *
 *  or use @numerator/denominator on s_format
 *  For example, 
 *      media-ctl -V "'tw8842 4-0044 dtva':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
 *  In this case, ignore set_format routine.    
 *
 */
static int tw8842_dtva_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_to_internal100(&dtv->fi, fi);
	bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator,
		dtv->fi.interval.numerator,
		dtv->fi.interval.denominator);

	return 0;
}

/**
 * @see s_dv_timings    VIDIOC_S_DV_TIMINGS
 *
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev3 --set-dv-bt-timings index=[0..9]
 * 
 *  to get index, use
 *      v4l2-ctl -d /dev/v4l-subdev3 --list-dv-timings 1
 */
static int tw8842_dtva_s_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	int ret;

	if (!timings)
		return -EINVAL;

	if (v4l2_match_dv_timings(&dtv->timings, timings, 0, false)) {
		bk_pr_debug("%s match\n",__func__);
		dtv->s_dv_timings = 1;
		return 0;
	}
		
	if (!v4l2_valid_dv_timings(timings, &tw8842_dtv_timings_cap,
				   NULL, NULL)) {
        bk_pr_err("%s:%d exit\n",__func__,__LINE__);				   
		return -ERANGE;
    }		

	mutex_lock(&state->mutex);

	ret = tw8842_dtv_check_video_timings(state, timings);
	if (ret)
		goto error;

	dtv->timings = *timings;
    dtv->s_dv_timings = 1; /* enable flag */
	mutex_unlock(&state->mutex);

	return 0;

error:
	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @g_dv_timings    VIDIOC_G_DV_TIMINGS
 *
 * command: 
 *  v4l2-ctl -d /dev/v4l-subdev3 --get-dv-timings
 *
 */
static int tw8842_dtva_g_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);

	mutex_lock(&state->mutex);
	*timings = dtv->timings;
	mutex_unlock(&state->mutex);

	return 0;
}


/**
 * @see query_dv_timings VIDIOC_QUERY_DV_TIMINGS
 *
 * command
 *   v4l2-ctl -d /dev/v4l-subdev3 --query-dv-timings
 *
 * Note: Do not update dtv->timings	
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev3 --set-dv-bt-timings query
 */
 
/* Note: depend on DTV, the measure polarity can be changed.
root@salvator-x:~# v4l2-ctl -d /dev/v4l-subdev3 --query-dv-timings
        Active width: 720
        Active height: 480
        Total width: 858
        Total height: 130
        Frame format: progressive
        Polarities: -vsync -hsync
        Pixelclock: 6685707 Hz (59.94 frames per second)
        Horizontal frontporch: 15
        Horizontal sync: 62
        Horizontal backporch: 61
        Vertical frontporch: 7
        Vertical sync: -388
        Vertical backporch: 31
        Standards: 
        Flags: 
root@salvator-x:~# 
root@salvator-x:~# v4l2-ctl -d /dev/v4l-subdev3 --query-dv-timings
        Active width: 720
        Active height: 480
        Total width: 858
        Total height: 525
        Frame format: progressive
        Polarities: +vsync +hsync
        Pixelclock: 26999973 Hz (59.94 frames per second)
        Horizontal frontporch: 15
        Horizontal sync: 62
        Horizontal backporch: 61
        Vertical frontporch: 8
        Vertical sync: 6
        Vertical backporch: 31
        Standards: 
        Flags: 
root@salvator-x:~#
*/    

static int tw8842_dtva_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	u8 double_clock;
	int ret;

	pr_debug("In %s\n", __func__);

	if (!timings)
		return -EINVAL;

	if(state->is_dummy) {
		// fill_dv_timings without pixelclock
		ret = tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_DTVA_SINK, timings); 
		return ret;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	if(tw8842_check_vdloss(state, TW8842_CSI2_DTVA_SINK)) {
		pr_debug("%s VDLoss\n", __func__);
		return -ENOLINK;
	}
	
	tw8842_measure_init(state, TW8842_MEASURE_SRC_DTVA);	
	if (tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_DTVA, 50)) {
		pr_debug("%s No Signal\n", __func__);
		return -ENOLINK;
	}

	timings->type = V4L2_DV_BT_656_1120;
	dtv->double_clocked = 0;
	double_clock=0;
	/* update timings */
	tw8842_measure_read(state, TW8842_MEASURE_SRC_DTVA, timings, &double_clock);
	if(double_clock)
		dtv->double_clocked =1;
    
	return 0;
}

static const struct v4l2_subdev_video_ops tw8842_video_ops_dtva = {
	.g_input_status = tw8842_dtva_g_input_status,
	.s_stream = tw8842_dtva_s_stream,
	.g_pixelaspect = tw8842_dtv_g_pixelaspect,	/*common*/
    .g_frame_interval = tw8842_dtva_g_frame_interval,
    .s_frame_interval = tw8842_dtva_s_frame_interval,
	.s_dv_timings = tw8842_dtva_s_dv_timings,
	.g_dv_timings = tw8842_dtva_g_dv_timings,
	.query_dv_timings = tw8842_dtva_query_dv_timings,
};


/* -----------------------------------------------------------------------------
 * v4l2_subdev_pad_ops
 */
 
/**
 * @see enum_mbus_code
 */ 
static int tw8842_dtva_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_pad_config *cfg,
				  struct v4l2_subdev_mbus_code_enum *code)
{
    bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
        __func__, code->pad, code->index, code->code, code->which);

    switch(code->index) {
    case 0: code->code = MEDIA_BUS_FMT_RGB888_1X24; break;
    case 1: code->code = MEDIA_BUS_FMT_UYVY8_1X16; break;
    case 2: code->code = MEDIA_BUS_FMT_UYVY8_2X8; break;
    default:
        return -EINVAL;
    }			    
    
	return 0;
}



/**
 * @see get_fmt
 *
 * Command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 dtva':0"
 *  media-ctl --get-v4l2 "'tw8842 4-0044 dtva':1"
 *
 * If pad is 0, it reads sil9135, and dtva.
 */
static int tw8842_dtva_get_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	struct v4l2_mbus_framefmt *mbusformat;
	int ret;

	bk_pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 		

	if (sdformat->pad == TW8842_DTVA_SINK) {

		if(state->is_dummy) {
			return 0;
        }			    

        ret = sil9135_get_format(state, DAUGHTER_CARD_A, sdformat);
        if(ret) {
            bk_pr_debug("Err %s sil9135_get_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }

        //check code,width,height and VDLoss
		ret = tw8842_dtva_check_format(state, sdformat);
		if(ret) {
            bk_pr_debug("Err %s tw8842_dtva_check_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }

        return 0;
	}

	if (sdformat->pad != TW8842_DTVA_CSI2_SOURCE)
		return -EINVAL;

	sdformat->format = dtv->format;

	return 0;
}

/**
 * propagete dtva to tx
 */
static int tw8842_dtva_propagate_to_csi2(struct tw8842_dtva *dtv)
{
    struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	struct tw8842_csi2 *tx = &state->tx;
	struct v4l2_subdev *sd = &tx->sd;
   
    tx->format  = dtv->format;
	tx->timings = dtv->timings;  
	tx->fi      = dtv->fi;
	tx->meas    = dtv->meas;

	tw8842_print_dtv_info("propagate",state,&tx->format,&tx->timings,&tx->fi);

	return tw8842_csi2_set_pixelrate(sd, tx->timings.bt.pixelclock);
}


/**
 * @see set_fmt
 *
 * command
 *  media-ctl -V "'tw8842 4-0044 dtva':0 [fmt:RGB888_1X24/1280x720 field:none]"
 *  media-ctl -V "'tw8842 4-0044 dtva':1 [fmt:RGB888_1X24/1280x720 field:none]"
 *
 * if pad is 0, it updates SIL9135, dtva. 

 * if you executed tw8842_dtva_s_dv_timings(), it using dtv->timings.bt.
 * else, it uses dtv->format and dtv->fi(fps) to find out dtv->timings.bt.
 * If it successed, it updates the scaler(1080P Panel), and propagete info to tx.
 *
 * If you using @n/d notation on media-ctl command,
 *  the media-ctl executes set_fmt first, and then executes s_frame_interval.
 * So, execute twice. For example
 *  media-ctl -V "'tw8842 4-0044 dtva':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *  media-ctl -V "'tw8842 4-0044 dtva':1 [fmt:RGB888_1X24/1280x720 field:none]"
 */
static int tw8842_dtva_set_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_dtva *dtv = tw8842_sd_to_dtva(sd);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_dv_timings timings;
	struct v4l2_bt_timings *bt;
	int sd_p, bt_p;	
	int ret;

	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_debug("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		pr_debug("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code,
			sdformat->format.field);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}

	
	if (sdformat->pad == TW8842_DTVA_SINK) {	
		if(state->is_dummy) {
			return 0;
        }			

        ret = tw8842_init_sil9135(state, DAUGHTER_CARD_A, 
            sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? 
		        SIL9135_MODE_RGB24 : SIL9135_MODE_YUV16);
        
        ret = tw8842_wait_sil9135_format(state, DAUGHTER_CARD_A, &sdformat->format);
		        
		tw8842_setup_dtv_regs(state, DAUGHTER_CARD_A, &sdformat->format);

	    ret = tw8842_check_vdloss_wait(state,TW8842_CSI2_DTVA_SINK, 333);
	    if(ret) {
	        bk_pr_err("tw8842_check_vdloss_wait(,TW8842_CSI2_DTVA_SINK,) failed..\n");
	    } 

		return 0;
	}

	if (sdformat->pad != TW8842_DTVA_CSI2_SOURCE)
		return -EINVAL;

    dtv->format = sdformat->format; /* save */
    
    if(sdformat->format.field == V4L2_FIELD_INTERLACED 
    || sdformat->format.field == V4L2_FIELD_ALTERNATE) {
        if(sdformat->format.width==1440) {  
            dtv->double_clocked =1;
            dtv->format.width = 720;
        }            
    }        

	if(dtv->s_dv_timings) {
		dtv->s_dv_timings = 0;
		/*Note: use rx->timings that updated on s_dv_timings() */
		bk_pr_debug("%s Note dtv->s_dv_timings. %lldHz\n",__func__,dtv->timings.bt.pixelclock);

        bt = &dtv->timings.bt;
        sd_p = dtv->format.field == V4L2_FIELD_NONE ? 1 : 0;
        bt_p = bt->interlaced ? 0 : 1; /*  */
			
	    if(dtv->format.width != bt->width
	    || dtv->format.height != bt->height
	    || sd_p != bt_p)
		    bk_pr_debug("Warning %s Conflict %dx%d%s <-> bt:%dx%d%s\n",
			    __func__,
			    dtv->format.width, dtv->format.height, sd_p ? "P":"I",
			    bt->width, bt->height, bt_p ? "P":"I");		
	}
	else {
		ret=tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_DTVA_SINK, &timings);	
		if(ret) {
			bk_pr_debug("Debug %s Fail tw8842_dtv_fill_dv_timings(,TW8842_CSI2_DTVA_SINK,)\n",__func__);
			dtv->timings = timings;			
			/* Note: 
			   media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
			   On the upper command, media-ctl executes set_format first, 
			   and then execute s_frame_interval when set_format() has return 0. 
			   Return 0 for the future action, ex, s_frame_interval */
			return 0; 
		}		
		dtv->timings = timings; /* save */
	}

	tw8842_setup_dtv_polarity(state, DAUGHTER_CARD_A, &dtv->timings.bt);
    tw8842_measure_read_start_value(state, TW8842_CSI2_DTVA_SINK, &dtv->meas);
	tw8842_setup_scaler_regs(state, TW8842_CSI2_DTVA_SINK);    
	tw8842_dtva_propagate_to_csi2(dtv);

	return 0;
}



static const struct v4l2_subdev_pad_ops tw8842_pad_ops_dtva = {
	.enum_mbus_code = tw8842_dtva_enum_mbus_code,
	.get_fmt = tw8842_dtva_get_format,
	.set_fmt = tw8842_dtva_set_format,
	.dv_timings_cap = tw8842_dtv_dv_timings_cap,	/*common*/
	.enum_dv_timings = tw8842_dtv_enum_dv_timings,	/*common*/
};

/* -----------------------------------------------------------------------------
 * v4l2_subdev_ops
 */

static const struct v4l2_subdev_ops tw8842_ops_dtva = {
	.video = &tw8842_video_ops_dtva,
	.pad = &tw8842_pad_ops_dtva,
};

/* -----------------------------------------------------------------------------
 * Controls
 */

static const char * const dtv_ctrl_patgen_menu[] = {
	"Disabled",
	"White Border",
	"White Cross",
	"Gray Ramp",
	"Blue (YUV)",
	"Blue (RGB)",
	"White Checker",
	"Diagonal1",
	"Diagonal2",
	"Gray Raster"
};

/**
 * @see s_ctrl
 *
 * REG056[7] 1:Enable
 * REG056[3:0] patterns 
 */
static int tw8842_dtva_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tw8842_dtva *dtv = tw8842_ctrl_to_dtva(ctrl);
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);
	struct i2c_client *client = state->client;
	int ret;
	u8 pattern;
	u8 tmp;

	if(state->is_dummy) {
		return 0;
	}

	switch (ctrl->id) {
	case V4L2_CID_TEST_PATTERN:
		pattern = ctrl->val;
		if(pattern) {
			pattern--;
			WriteTW8842(client, 0xFF, 0);
			ReadTW8842(client, 0x56, &tmp);
			tmp &= ~0x0F;
			tmp |= 0x80;
			WriteTW8842(client,0x56, tmp | pattern);

		}
		else {
			WriteTW8842(client, 0xFF, 0);
			ReadTW8842(client, 0x56, &tmp);
			WriteTW8842(client, 0x56, tmp & ~0x80);
		}
		ret = 0;
		break;
	default:
		return -EINVAL;
	}

	return ret;
}

static const struct v4l2_ctrl_ops tw8842_dtva_ctrl_ops = {
	.s_ctrl = tw8842_dtva_s_ctrl,
};

static int tw8842_dtva_init_controls(struct tw8842_dtva *dtv)
{
	struct tw8842_state *state = tw8842_dtva_to_state(dtv);

	v4l2_ctrl_handler_init(&dtv->ctrl_hdl, 1);

	/* Use our mutex for the controls */
	dtv->ctrl_hdl.lock = &state->mutex;

	v4l2_ctrl_new_std_menu_items(&dtv->ctrl_hdl, &tw8842_dtva_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(dtv_ctrl_patgen_menu) - 1,
				     0, 0, dtv_ctrl_patgen_menu);

	dtv->sd.ctrl_handler = &dtv->ctrl_hdl;
	if (dtv->ctrl_hdl.error) {
		v4l2_ctrl_handler_free(&dtv->ctrl_hdl);
		return dtv->ctrl_hdl.error;
	}

	return v4l2_ctrl_handler_setup(&dtv->ctrl_hdl);
}

int tw8842_dtva_init(struct tw8842_state *state, struct tw8842_dtva *dtv)
{
	static const struct v4l2_dv_timings cea1280x720 =
		V4L2_DV_BT_CEA_1280X720P60;
	int ret;

	dtv->timings = cea1280x720;
	dtv->format.width = dtv->timings.bt.width;
	dtv->format.height = dtv->timings.bt.height;
	dtv->format.code = MEDIA_BUS_FMT_UYVY8_1X16; 
	dtv->format.field = V4L2_FIELD_NONE;
	dtv->format.colorspace = V4L2_COLORSPACE_REC709;
	dtv->aspect_ratio.numerator = 16;
	dtv->aspect_ratio.denominator = 9;
    dtv->fi.interval.numerator = 1;
	dtv->fi.interval.denominator = 60; 
	dtv->s_dv_timings = 0;
	dtv->double_clocked = 0;
	dtv->streaming = false;

	tw8842_subdev_init(&dtv->sd, state, &tw8842_ops_dtva,
			    MEDIA_ENT_F_IO_DTV, "dtva");
	pr_err("%s %s\n",__func__, dtv->sd.name); 

	dtv->pads[TW8842_DTVA_SINK].flags = MEDIA_PAD_FL_SINK;
	dtv->pads[TW8842_DTVA_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&dtv->sd.entity,
				     TW8842_DTVA_NR_PADS, dtv->pads);
	if (ret)
		return ret;

	ret = tw8842_dtva_init_controls(dtv);
	if (ret)
		goto err_free_media;

    pr_debug("In %s success!\n",__func__);

	return 0;

err_free_media:
	media_entity_cleanup(&dtv->sd.entity);

	return ret;
}

void tw8842_dtva_cleanup(struct tw8842_dtva *dtv)
{
	v4l2_device_unregister_subdev(&dtv->sd);
	media_entity_cleanup(&dtv->sd.entity);
	v4l2_ctrl_handler_free(&dtv->ctrl_hdl);
}


//=======================================================
// DTVB
//=======================================================

/**
 * @see g_input_status
 *
 */
static int tw8842_dtvb_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
    int ret;

	if(state->is_dummy) {
	    *status = 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8842_check_vdloss(state, TW8842_CSI2_DTVB_SINK);
	if(ret) {
	    *status = V4L2_IN_ST_NO_SIGNAL;
	}	
	else {
	    tw8842_measure_init(state, TW8842_MEASURE_SRC_DTVB);
	    ret = tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_DTVB, 50);
	    *status = ret ? V4L2_IN_ST_NO_SIGNAL : 0;
	}
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see s_stream
 *
 */
static int tw8842_dtvb_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	int ret;
	int test=0;

	bk_pr_err("%s enable:%d\n", __func__, enable);
	bk_pr_debug("%s enable:%d\n", __func__, enable);

	mutex_lock(&state->mutex);

	dtv->streaming = enable;

	//Co-work with a patch on rcar_csi2_s_stream()
	if(enable)
		if(dtv->timings.bt.interlaced)
			test = tw8842_wait_dtv_field(state, TW8842_MEASURE_SRC_DTVB, 
			    dtv->fi.interval.denominator == 2500 ? 1:0);

	//ret=tw8842_mipi_power(state, enable);
	if(enable) {
	    //tw8842_wait_1_frame(state, &dtv->fi);	
		ret = tw8842_mipi_check_MipiOn(state);
		if(ret) {
			pr_err("ERROR on %s MIPI_ON failed\n",__func__);
			ret = -1;
		}
        //BKNote: Do not add prink on the release version
		//if(dtv->timings.bt.interlaced) {
		//    tw8842_print_dtv_field(state, TW8842_MEASURE_SRC_DTVB, test);
        //}
	}

	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @see g_frame_interval    VIDIOC_SUBDEV_G_FRAME_INTERVAL
 *
 * command
 *	v4l2-ctl -d /dev/v4l-subdev4 --get-subdev-fps 1
 */
static int tw8842_dtvb_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_from_internal100(fi, &dtv->fi);	
	bk_pr_debug("%s @%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator);

	return 0;
}

/**
 * @see s_frame_interval    VIDIOC_SUBDEV_S_FRAME_INTERVAL
 *
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev4 --set-subdev-fps pad=1,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev4 --set-subdev-fps pad=1,fps=59.94
 *
 *  or use @numerator/denominator on s_format
 *  For example, 
 *      media-ctl -V "'tw8842 4-0044 dtvb':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
 *  In this case, ignore set_format routine.    
 */
static int tw8842_dtvb_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_to_internal100(&dtv->fi, fi);
	bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator,
		dtv->fi.interval.numerator,
		dtv->fi.interval.denominator);

	return 0;
}

/**
 * @see s_dv_timings    VIDIOC_S_DV_TIMINGS
 *
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev4 --set-dv-bt-timings index=[0..9]
 * 
 *  to get index, use
 *      v4l2-ctl -d /dev/v4l-subdev4 --list-dv-timings 1
 */

static int tw8842_dtvb_s_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	int ret;
	
	if (!timings) {
		return -EINVAL;
    }
	if (v4l2_match_dv_timings(&dtv->timings, timings, 0, false)) {
		bk_pr_debug("%s match\n",__func__);
		dtv->s_dv_timings = 1;
		return 0;
    }
	if (!v4l2_valid_dv_timings(timings, &tw8842_dtv_timings_cap,
				   NULL, NULL)) {
        bk_pr_err("%s:%d exit\n",__func__,__LINE__);				   
		return -ERANGE;
    }
    
	ret = tw8842_dtv_check_video_timings(state, timings);
	if (ret)
	    return ret;

	mutex_lock(&state->mutex);
	dtv->timings = *timings;
    dtv->s_dv_timings = 1;
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @g_dv_timings    VIDIOC_G_DV_TIMINGS
 *
 * command: 
 *  v4l2-ctl -d /dev/v4l-subdev4 --get-dv-timings
 *
 */
static int tw8842_dtvb_g_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);

	mutex_lock(&state->mutex);
	*timings = dtv->timings;
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see query_dv_timings VIDIOC_QUERY_DV_TIMINGS
 * 
 * command
 *   v4l2-ctl -d /dev/v4l-subdev4 --query-dv-timings
 *
 * Note: Do not update dtv->timings
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev4 --set-dv-bt-timings query	
 */

static int tw8842_dtvb_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	u8 double_clock;
	int ret;

	pr_debug("In %s\n", __func__);

	if (!timings)
		return -EINVAL;

	if(state->is_dummy) {
	    // fill_dv_timings without pixelclock
		ret = tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_DTVB_SINK, timings);
#if 0
		if(ret)
			bk_pr_err("%s fail tw8842_dtv_fill_dv_timings\n",__func__);
		/* Note: Return 0 for the future action, ex, s_frame_interval */
		return 0;
#else
        return ret;
#endif		
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	if(tw8842_check_vdloss(state, TW8842_CSI2_DTVB_SINK)) {
		pr_debug("%s VDLoss\n", __func__);
		return -ENOLINK;
	}
	tw8842_measure_init(state, TW8842_MEASURE_SRC_DTVB);
	if (tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_DTVB, 50)) {
		pr_debug("%s No Signal\n", __func__);
		return -ENOLINK;
	}

	timings->type = V4L2_DV_BT_656_1120;
	dtv->double_clocked = 0;
	double_clock=0;
	/* update timings */
	tw8842_measure_read(state, TW8842_MEASURE_SRC_DTVB, timings, &double_clock);
	if(double_clock)
		dtv->double_clocked =1;

	return 0;
}

static const struct v4l2_subdev_video_ops tw8842_video_ops_dtvb = {
	.g_input_status = tw8842_dtvb_g_input_status,
	.s_stream = tw8842_dtvb_s_stream,
	.g_pixelaspect = tw8842_dtv_g_pixelaspect, /*common*/
    .g_frame_interval = tw8842_dtvb_g_frame_interval,
    .s_frame_interval = tw8842_dtvb_s_frame_interval,	
	.s_dv_timings = tw8842_dtvb_s_dv_timings,
	.g_dv_timings = tw8842_dtvb_g_dv_timings,
	.query_dv_timings = tw8842_dtvb_query_dv_timings,
};

/**
 * @see enum_mbus_code
 */ 
static int tw8842_dtvb_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_pad_config *cfg,
				  struct v4l2_subdev_mbus_code_enum *code)
{
    bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
        __func__, code->pad, code->index, code->code, code->which);

    switch(code->index) {
    case 0: code->code = MEDIA_BUS_FMT_RGB888_1X24; break;
    case 1: code->code = MEDIA_BUS_FMT_UYVY8_1X16; break;
    case 2: code->code = MEDIA_BUS_FMT_UYVY8_2X8; break;
    default:
        return -EINVAL;
    }			    
    
	return 0;
}


/**
 * @see get_fmt
 *
 * Command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 dtvb':0"
 *  media-ctl --get-v4l2 "'tw8842 4-0044 dtvb':1"
 *
 * If pad is 0, it reads sil9135, and dtvb.
 *
 *
 */
static int tw8842_dtvb_get_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	struct v4l2_mbus_framefmt *mbusformat;
	int ret;

	bk_pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 		

	if (sdformat->pad == TW8842_DTVB_SINK) {

		if(state->is_dummy) {
			return 0;
        }			
        ret = sil9135_get_format(state, DAUGHTER_CARD_B, sdformat);
        if(ret) {
            bk_pr_debug("Err %s sil9135_get_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }

		ret = tw8842_dtvb_check_format(state, sdformat);
		if(ret) {
            bk_pr_debug("Err %s tw8842_dtvb_check_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }
        
        return 0;
	}

	if (sdformat->pad != TW8842_DTVB_CSI2_SOURCE)
		return -EINVAL;

	sdformat->format = dtv->format;

    tw8842_pr_mbus_framefmt(__func__, state, &sdformat->format);

	return 0;
}

/**
 * propagete dtvb to tx
 */
static int tw8842_dtvb_propagate_to_csi2(struct tw8842_dtvb *dtv)
{
    struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	struct tw8842_csi2 *tx = &state->tx;
	struct v4l2_subdev *sd = &tx->sd;
		        
    tx->format  = dtv->format;
	tx->timings = dtv->timings;  
	tx->fi      = dtv->fi;
	tx->meas    = dtv->meas;

    tw8842_print_dtv_info("propagate",state,&tx->format,&tx->timings,&tx->fi);
    		
	return tw8842_csi2_set_pixelrate(sd, tx->timings.bt.pixelclock);
}

/**
 * @see set_fmt
 *
 * command
 *  media-ctl -V "'tw8842 4-0044 dtvb':0 [fmt:RGB888_1X24/1280x720 field:none]"
 *  media-ctl -V "'tw8842 4-0044 dtvb':1 [fmt:RGB888_1X24/1280x720 field:none]"
 *
 * if pad is 0, it updates SIL9135, dtvb. 

 * if you executed tw8842_dtvb_s_dv_timings(), it using dtv->timings.bt.
 * else, it uses dtv->format and dtv->fi(fps) to find out dtv->timings.bt.
 * If it successed, it updates the scaler(1080P Panel), and propagete info to tx.
 *
 * If you using @n/d notation on media-ctl command,
 *  the media-ctl executes set_fmt first, and then executes s_frame_interval.
 * So, execute twice. For example
 *  media-ctl -V "'tw8842 4-0044 dtvb':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *  media-ctl -V "'tw8842 4-0044 dtvb':1 [fmt:RGB888_1X24/1280x720 field:none]"
 */
static int tw8842_dtvb_set_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_dtvb *dtv = tw8842_sd_to_dtvb(sd);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_dv_timings timings;
	struct v4l2_bt_timings *bt;
	int sd_p, bt_p;	
	int ret;

	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_debug("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		pr_debug("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code,
			sdformat->format.field);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}

	if (sdformat->pad == TW8842_DTVB_SINK) {
	
		if(state->is_dummy) {
			return 0;
        }			

        ret = tw8842_init_sil9135(state, DAUGHTER_CARD_B, 
            sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? 
		        SIL9135_MODE_RGB24 : SIL9135_MODE_YUV16);
        
        ret = tw8842_wait_sil9135_format(state, DAUGHTER_CARD_B, &sdformat->format);
        
		tw8842_setup_dtv_regs(state, DAUGHTER_CARD_B, &sdformat->format);
	    ret = tw8842_check_vdloss_wait(state,TW8842_CSI2_DTVB_SINK, 333);
	    if(ret) {
	        bk_pr_err("tw8842_check_vdloss_wait(,TW8842_CSI2_DTVB_SINK,) failed..\n");
	    } 
				
		return 0;
	}


	if (sdformat->pad != TW8842_DTVB_CSI2_SOURCE)
		return -EINVAL;

    dtv->format = sdformat->format; /* save */
    tw8842_pr_mbus_framefmt(__func__, state, &sdformat->format);
    
    if(sdformat->format.field == V4L2_FIELD_INTERLACED 
    || sdformat->format.field == V4L2_FIELD_ALTERNATE) {
        if(sdformat->format.width==1440) {  
            dtv->double_clocked =1;
            dtv->format.width = 720;
        }            
    }        

	if(dtv->s_dv_timings) {
		dtv->s_dv_timings = 0;
		/*Note: use rx->timings that updated on s_dv_timings() */
		bk_pr_debug("%s Note dtv->s_dv_timings. %lldHz\n",__func__,dtv->timings.bt.pixelclock);

        bt = &dtv->timings.bt;
        sd_p = dtv->format.field == V4L2_FIELD_NONE ? 1 : 0;
        bt_p = bt->interlaced ? 0 : 1; /*  */
			
	    if(dtv->format.width != bt->width
	    || dtv->format.height != bt->height
	    || sd_p != bt_p)
		    bk_pr_debug("Warning %s Conflict %dx%d%s <-> bt:%dx%d%s\n",
			    __func__,
			    dtv->format.width, dtv->format.height, sd_p ? "P":"I",
			    bt->width, bt->height, bt_p ? "P":"I");		
	}
	else {
		ret=tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_DTVB_SINK, &timings);	
		if(ret) {
			bk_pr_debug("Debug %s Fail tw8842_dtv_fill_dv_timings(,TW8842_CSI2_DTVB_SINK,)\n",__func__);
			dtv->timings = timings;			
			/* Note: 
			   media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
			   On the upper command, media-ctl executes set_format first, 
			   and then execute s_frame_interval when set_format() has return 0. 
			   Return 0 for the future action, ex, s_frame_interval */			               			   
			return 0; 
		}		
		dtv->timings = timings; /* save */
	}

	tw8842_setup_dtv_polarity(state, DAUGHTER_CARD_B, &dtv->timings.bt);
    tw8842_measure_read_start_value(state, TW8842_CSI2_DTVB_SINK, &dtv->meas);
	tw8842_setup_scaler_regs(state, TW8842_CSI2_DTVB_SINK);
	tw8842_dtvb_propagate_to_csi2(dtv);

	return 0;
}

static const struct v4l2_subdev_pad_ops tw8842_pad_ops_dtvb = {
	.enum_mbus_code = tw8842_dtvb_enum_mbus_code,
	.get_fmt = tw8842_dtvb_get_format,
	.set_fmt = tw8842_dtvb_set_format,
	.dv_timings_cap = tw8842_dtv_dv_timings_cap,	/*common*/
	.enum_dv_timings = tw8842_dtv_enum_dv_timings,	/*common*/
};

static const struct v4l2_subdev_ops tw8842_ops_dtvb = {
	.video = &tw8842_video_ops_dtvb,
	.pad = &tw8842_pad_ops_dtvb,
};

/**
 * @see s_ctrl
 *
 * REG0B6[7] 1:Enable
 * REG0B6[3:0] patterns 
 */
static int tw8842_dtvb_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tw8842_dtvb *dtv = tw8842_ctrl_to_dtvb(ctrl);
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);
	struct i2c_client *client = state->client;
	int ret;
	u8 pattern;
	u8 tmp;

	if(state->is_dummy) {
		return 0;
	}

	switch (ctrl->id) {
	case V4L2_CID_TEST_PATTERN:
		pattern = ctrl->val;
		if(pattern) {
			pattern--;
			WriteTW8842(client, 0xFF, 0);
			ReadTW8842(client, 0xB6, &tmp);
			tmp &= ~0x0F;
			tmp |= 0x80;
			WriteTW8842(client,0xB6, tmp | pattern);
		}
		else {
			WriteTW8842(client, 0xFF, 0);
			ReadTW8842(client, 0xB6, &tmp);
			WriteTW8842(client, 0xB6, tmp & ~0x80);
		}
		ret = 0;
		break;
	default:
		return -EINVAL;
	}

	return ret;
}

static const struct v4l2_ctrl_ops tw8842_dtvb_ctrl_ops = {
	.s_ctrl = tw8842_dtvb_s_ctrl,
};

static int tw8842_dtvb_init_controls(struct tw8842_dtvb *dtv)
{
	struct tw8842_state *state = tw8842_dtvb_to_state(dtv);

	v4l2_ctrl_handler_init(&dtv->ctrl_hdl, 1);

	/* Use our mutex for the controls */
	dtv->ctrl_hdl.lock = &state->mutex;

	v4l2_ctrl_new_std_menu_items(&dtv->ctrl_hdl, &tw8842_dtvb_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(dtv_ctrl_patgen_menu) - 1,
				     0, 0, dtv_ctrl_patgen_menu);

	dtv->sd.ctrl_handler = &dtv->ctrl_hdl;
	if (dtv->ctrl_hdl.error) {
		v4l2_ctrl_handler_free(&dtv->ctrl_hdl);
		return dtv->ctrl_hdl.error;
	}

	return v4l2_ctrl_handler_setup(&dtv->ctrl_hdl);
}


int tw8842_dtvb_init(struct tw8842_state *state, struct tw8842_dtvb *dtv)
{
	static const struct v4l2_dv_timings cea1280x720 =
		V4L2_DV_BT_CEA_1280X720P60;
	int ret;

	dtv->timings = cea1280x720;
	dtv->format.width = dtv->timings.bt.width;
	dtv->format.height = dtv->timings.bt.height;
	dtv->format.code = MEDIA_BUS_FMT_UYVY8_1X16;
	dtv->format.field = V4L2_FIELD_NONE;
	dtv->format.colorspace = V4L2_COLORSPACE_REC709;
	dtv->aspect_ratio.numerator = 16;
	dtv->aspect_ratio.denominator = 9;
    dtv->fi.interval.numerator = 1;
	dtv->fi.interval.denominator = 60; 
	dtv->s_dv_timings = 0;
	dtv->double_clocked = 0;
	dtv->streaming = false;

	tw8842_subdev_init(&dtv->sd, state, &tw8842_ops_dtvb,
			    MEDIA_ENT_F_IO_DTV, "dtvb");
	pr_err("%s %s\n",__func__, dtv->sd.name); 


	dtv->pads[TW8842_DTVB_SINK].flags = MEDIA_PAD_FL_SINK;
	dtv->pads[TW8842_DTVB_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&dtv->sd.entity,
				     TW8842_DTVB_NR_PADS, dtv->pads);
	if (ret)
		return ret;

	ret = tw8842_dtvb_init_controls(dtv);
	if (ret)
		goto err_free_media;

    pr_debug("In %s success!\n",__func__);

	
    
	return 0;

err_free_media:
	media_entity_cleanup(&dtv->sd.entity);

	return ret;
}
void tw8842_dtvb_cleanup(struct tw8842_dtvb *dtv)
{
	v4l2_device_unregister_subdev(&dtv->sd);
	media_entity_cleanup(&dtv->sd.entity);
	v4l2_ctrl_handler_free(&dtv->ctrl_hdl);
}

//=======================================================
// LVDS RX1
//=======================================================

/**
 * @see g_input_status
 *
 */
static int tw8842_lvdsrx1_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);
	int ret;

	if(state->is_dummy) {
	    *status = 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8842_check_vdloss(state, TW8842_CSI2_LVDSRX1_SINK);
	if(ret) {
	    *status = V4L2_IN_ST_NO_SIGNAL;
	}
	else {
	    tw8842_measure_init(state, TW8842_MEASURE_SRC_LVDSRX1);
	    ret = tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_LVDSRX1, 50);
	    *status = ret ? V4L2_IN_ST_NO_SIGNAL : 0;
	}
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see s_stream
 *
 */
static int tw8842_lvdsrx1_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);
	int ret;
	int test=0;

	bk_pr_debug("%s enable:%d\n", __func__, enable);

	lvds->streaming = enable;

	//Co-work with a patch on rcar_csi2_s_stream()
	if(enable)
		if(lvds->timings.bt.interlaced)
			test = tw8842_wait_dtv_field(state, TW8842_MEASURE_SRC_LVDSRX1, 
			    lvds->fi.interval.denominator == 2500 ? 1:0);

	//ret=tw8842_mipi_power(state, enable);
	if(enable) {
    	//tw8842_wait_1_frame(state, &lvds->fi);
		ret = tw8842_mipi_check_MipiOn(state);
		if(ret) {
			pr_err("ERROR on %s MIPI_ON failed\n",__func__);
			ret = -1;
		}
        //BKNote: Do not add prink on the release version
		//if(lvds->timings.bt.interlaced) {
		//    tw8842_print_dtv_field(state, TW8842_MEASURE_SRC_LVDSRX1, test);
        //}		
	}

	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @see g_frame_interval    VIDIOC_SUBDEV_G_FRAME_INTERVAL
 *
 * command
 *	v4l2-ctl -d /dev/v4l-subdev5 --get-subdev-fps 1
 */
static int tw8842_lvdsrx1_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_lvdsrx1 *dtv = tw8842_sd_to_lvdsrx1(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_from_internal100(fi, &dtv->fi);
	bk_pr_debug("In %s @%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator);

	return 0;
}

/**
 * @see s_frame_interval    VIDIOC_SUBDEV_S_FRAME_INTERVAL
 *
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev5 --set-subdev-fps pad=1,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev5 --set-subdev-fps pad=1,fps=59.94
 *
 *  or use @numerator/denominator on s_format
 *  For example, 
 *      media-ctl -V "'tw8842 4-0044 lvdsrx1':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *  In this case, ignore set_format routine.    
 */
static int tw8842_lvdsrx1_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_lvdsrx1 *dtv = tw8842_sd_to_lvdsrx1(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_to_internal100(&dtv->fi, fi);
	bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator,
		dtv->fi.interval.numerator,
		dtv->fi.interval.denominator);
	

	return 0;
}

/**
 * @see s_dv_timings    VIDIOC_S_DV_TIMINGS
 *
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev5 --set-dv-bt-timings index=[0..9]
 * 
 *  to get index, use
 *      v4l2-ctl -d /dev/v4l-subdev5 --list-dv-timings 1
 */

static int tw8842_lvdsrx1_s_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);
	int ret;
	
	if (!timings)
		return -EINVAL;

	if (v4l2_match_dv_timings(&lvds->timings, timings, 0, false)) {
		bk_pr_debug("%s match\n",__func__);
		lvds->s_dv_timings = 1;
		return 0;
	}


	if (!v4l2_valid_dv_timings(timings, &tw8842_dtv_timings_cap,
				   NULL, NULL)) {
        bk_pr_err("%s:%d exit\n",__func__,__LINE__);				   
		return -ERANGE;
    }
    
	mutex_lock(&state->mutex);

	ret = tw8842_dtv_check_video_timings(state, timings);
	if (ret)
		goto error;

	lvds->timings = *timings;
    lvds->s_dv_timings = 1;
	mutex_unlock(&state->mutex);

	return 0;

error:
	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @g_dv_timings    VIDIOC_G_DV_TIMINGS
 *
 * command: 
 *  v4l2-ctl -d /dev/v4l-subdev5 --get-dv-timings
 *
 */
static int tw8842_lvdsrx1_g_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);

	mutex_lock(&state->mutex);
	*timings = lvds->timings;
	mutex_unlock(&state->mutex);

	return 0;
}

/* BKFYI
 On LVDSRX1 and LVDXRX2, we can use hPeriod, hActive, vTotal(with +3) vFreq.

	mode	hPeriod	vPeriod		hActive vFreq
	720P 	1650	750			1280  	59.94
	1080P	2200    1125		1920	59.94
	480P 	858     525 		720		59.94
	576P	864		625			720		50
	480I	1716	261(264)	1440	59.60
	576I	1728	311(314)	1440	50.24
*/

/**
 * @see query_dv_timings VIDIOC_QUERY_DV_TIMINGS
 *
 * command
 *   v4l2-ctl -d /dev/v4l-subdev5 --query-dv-timings
 *
 * Note: Do not update rx->timings
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev5 --set-dv-bt-timings query	
 */

static int tw8842_lvdsrx1_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);
	u8 double_clock;
	int ret;

	pr_debug("In %s\n", __func__);

	if (!timings)
		return -EINVAL;

	if(state->is_dummy) {
	    // fill_dv_timings without pixelclock
		ret = tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_LVDSRX1_SINK, timings);
		return ret;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	if(tw8842_check_vdloss(state, TW8842_CSI2_LVDSRX1_SINK)) {
		pr_debug("%s VDLoss\n", __func__);
		return -ENOLINK;
	}
	tw8842_measure_init(state, TW8842_MEASURE_SRC_LVDSRX1);
	if (tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_LVDSRX1, 50)) {
		pr_debug("%s No Signal\n", __func__);
		return -ENOLINK;
	}

	timings->type = V4L2_DV_BT_656_1120;
	lvds->double_clocked = 0;
	
	/* update timings */
	ret = tw8842_measure_read_lvds(state, TW8842_MEASURE_SRC_LVDSRX1, timings, &double_clock);
	if(ret)
	    return ret;

	if(double_clock)
		lvds->double_clocked =1;

	return 0;
}

static const struct v4l2_subdev_video_ops tw8842_video_ops_lvdsrx1 = {
	.g_input_status = tw8842_lvdsrx1_g_input_status,
	.s_stream = tw8842_lvdsrx1_s_stream,
	.g_pixelaspect = tw8842_dtv_g_pixelaspect, /*common*/
    .g_frame_interval = tw8842_lvdsrx1_g_frame_interval,
    .s_frame_interval = tw8842_lvdsrx1_s_frame_interval,	
	.s_dv_timings = tw8842_lvdsrx1_s_dv_timings,
	.g_dv_timings = tw8842_lvdsrx1_g_dv_timings,
	.query_dv_timings = tw8842_lvdsrx1_query_dv_timings,
};

/**
 * @see enum_mbus_code
 */ 
static int tw8842_lvdsrx1_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_pad_config *cfg,
				  struct v4l2_subdev_mbus_code_enum *code)
{
    bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
        __func__, code->pad, code->index, code->code, code->which);

    if(code->index)
        return -EINVAL;
    code->code = MEDIA_BUS_FMT_RGB888_1X24;	
    
	return 0;
}

/**
 * @see get_fmt
 *
 * Command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 lvdsrx1':0"
 *  media-ctl --get-v4l2 "'tw8842 4-0044 lvdsrx1':1"
 *
 * If pad is 0, it reads sil9135, and lvdsrx1.
 */
static int tw8842_lvdsrx1_get_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);
	struct v4l2_mbus_framefmt *mbusformat;
	int ret;

	bk_pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);
			
			
	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 

	if (sdformat->pad == TW8842_LVDSRX1_SINK) {
		if(state->is_dummy) {
			return 0;
        }			
        
        ret = sil9135_get_format(state, DAUGHTER_CARD_B, sdformat);
        if(ret) {
            bk_pr_debug("Err %s sil9135_get_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }

		ret = tw8842_lvdsrx1_check_format(state, sdformat);
		if(ret) {
            bk_pr_debug("Err %s tw8842_lvdsrx1_check_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }
        
        return 0;
    }        


	if (sdformat->pad != TW8842_LVDSRX1_CSI2_SOURCE)
		return -EINVAL;

	sdformat->format = lvds->format;

	return 0;
}

/**
 * propagete lvdsrx1 to tx
 */
static int tw8842_lvdsrx1_propagate_to_csi2(struct tw8842_lvdsrx1 *dtv)
{
    struct tw8842_state *state = tw8842_lvdsrx1_to_state(dtv);
	struct tw8842_csi2 *tx = &state->tx;
	struct v4l2_subdev *sd = &tx->sd;
	
    tx->format  = dtv->format;
	tx->timings = dtv->timings;  
	tx->fi      = dtv->fi;
	tx->meas    = dtv->meas;

    tw8842_print_dtv_info("propagate",state,&tx->format,&tx->timings,&tx->fi);

	return tw8842_csi2_set_pixelrate(sd, tx->timings.bt.pixelclock);
}

/**
 * @see set_fmt
 *
 * command
 *  media-ctl -V "'tw8842 4-0044 lvdsrx1':0 [fmt:RGB888_1X24/1280x720 field:none]"
 *  media-ctl -V "'tw8842 4-0044 lvdsrx1':1 [fmt:RGB888_1X24/1280x720 field:none]"
 *
 * if pad is 0, it updates SIL9135, lvdsrx1. 

 * if you executed tw8842_lvdsrx1_s_dv_timings(), it using lvds->timings.bt.
 * else, it uses lvds->format and lvds->fi(fps) to find out lvds->timings.bt.
 * If it successed, it updates the scaler(1080P Panel), and propagete info to tx.
 *
 * If you using @n/d notation on media-ctl command,
 *  the media-ctl executes set_fmt first, and then executes s_frame_interval.
 * So, execute twice. For example
 *  media-ctl -V "'tw8842 4-0044 lvdsrx1':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *  media-ctl -V "'tw8842 4-0044 lvdsrx1':1 [fmt:RGB888_1X24/1280x720 field:none]"
 */
static int tw8842_lvdsrx1_set_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_lvdsrx1 *lvds = tw8842_sd_to_lvdsrx1(sd);
	struct tw8842_state *state = tw8842_lvdsrx1_to_state(lvds);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_dv_timings timings;
	struct v4l2_bt_timings *bt;
	int sd_p, bt_p;	
	int ret;

	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_debug("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		pr_debug("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code,
			sdformat->format.field);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}

	if (sdformat->pad == TW8842_LVDSRX1_SINK) {

        if(sdformat->format.code != MEDIA_BUS_FMT_RGB888_1X24) {
            bk_pr_err("Err %s support only MEDIA_BUS_FMT_RGB888_1X24\n",__func__);
        }
        ret = tw8842_init_sil9135(state, DAUGHTER_CARD_B, 
            sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? 
		        SIL9135_MODE_RGB24 : SIL9135_MODE_YUV16);

        ret = tw8842_wait_sil9135_format(state, DAUGHTER_CARD_B, &sdformat->format);

        tw8842_setup_dtv_regs(state, DAUGHTER_CARD_B, &sdformat->format);

	    ret = tw8842_check_vdloss_wait(state,TW8842_CSI2_LVDSRX1_SINK, 333);
	    if(ret) {
	        bk_pr_err("tw8842_check_vdloss_wait(,TW8842_CSI2_LVDSRX1_SINK,) failed..\n");
	    } 
        
        return 0;
	}



	if (sdformat->pad != TW8842_LVDSRX1_CSI2_SOURCE)
		return -EINVAL;

    lvds->format = sdformat->format; /* save */
    
    if(sdformat->format.field == V4L2_FIELD_INTERLACED 
    || sdformat->format.field == V4L2_FIELD_ALTERNATE) {
        if(sdformat->format.width==1440) {  
            lvds->double_clocked =1;
            lvds->format.width = 720;
        }            
    }        

	if(lvds->s_dv_timings) {
		lvds->s_dv_timings = 0;
		/*Note: use rx->timings that updated on s_dv_timings() */
		bk_pr_debug("%s Note dtv->s_dv_timings. %lldHz\n",__func__,lvds->timings.bt.pixelclock);

        bt = &lvds->timings.bt;
        sd_p = lvds->format.field == V4L2_FIELD_NONE ? 1 : 0;
        bt_p = bt->interlaced ? 0 : 1; /*  */
			
	    if(lvds->format.width != bt->width
	    || lvds->format.height != bt->height
	    || sd_p != bt_p)
		    bk_pr_debug("Warning %s Conflict %dx%d%s <-> bt:%dx%d%s\n",
			    __func__,
			    lvds->format.width, lvds->format.height, sd_p ? "P":"I",
			    bt->width, bt->height, bt_p ? "P":"I");		
	}
	else {
		ret=tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_LVDSRX1_SINK, &timings);	
		if(ret) {
			bk_pr_debug("Debug %s Fail tw8842_dtv_fill_dv_timings(,TW8842_CSI2_LVDSRX1_SINK,)\n",__func__);
			lvds->timings = timings;			
			/* Note: 
			   media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
			   On the upper command, media-ctl executes set_format first, 
			   and then execute s_frame_interval when set_format() has return 0. 
			   Return 0 for the future action, ex, s_frame_interval */
			return 0; 
		}		
		lvds->timings = timings; /* save */
	}


	tw8842_setup_lvdsrx_polarity(state, 0/*means TW8842_CSI2_LVDSRX1_SINK*/, &lvds->timings.bt);
	tw8842_measure_read_start_value(state, TW8842_CSI2_LVDSRX1_SINK, &lvds->meas);
	tw8842_setup_scaler_regs(state, TW8842_CSI2_LVDSRX1_SINK);
	tw8842_lvdsrx1_propagate_to_csi2(lvds);

	return 0;
}

static const struct v4l2_subdev_pad_ops tw8842_pad_ops_lvdsrx1 = {
	.enum_mbus_code = tw8842_lvdsrx1_enum_mbus_code,
	.get_fmt = tw8842_lvdsrx1_get_format,
	.set_fmt = tw8842_lvdsrx1_set_format,
	.dv_timings_cap = tw8842_dtv_dv_timings_cap,	/*common*/
	.enum_dv_timings = tw8842_dtv_enum_dv_timings,	/*common*/
};

static const struct v4l2_subdev_ops tw8842_ops_lvdsrx1 = {
	.video = &tw8842_video_ops_lvdsrx1,
	.pad = &tw8842_pad_ops_lvdsrx1,
};


int tw8842_lvdsrx1_init(struct tw8842_state *state, struct tw8842_lvdsrx1 *lvds)
{
	static const struct v4l2_dv_timings cea1280x720 =
		V4L2_DV_BT_CEA_1280X720P60;
	int ret;

	lvds->timings = cea1280x720;
	lvds->format.width = lvds->timings.bt.width;
	lvds->format.height = lvds->timings.bt.height;
	lvds->format.code = MEDIA_BUS_FMT_RGB888_1X24; 
	lvds->format.field = V4L2_FIELD_NONE;
	lvds->format.colorspace = V4L2_COLORSPACE_REC709;
	lvds->aspect_ratio.numerator = 16;
	lvds->aspect_ratio.denominator = 9;
	lvds->s_dv_timings = 0;
	lvds->double_clocked = 0;
	lvds->streaming = false;

	tw8842_subdev_init(&lvds->sd, state, &tw8842_ops_lvdsrx1,
			    MEDIA_ENT_F_IO_DTV, "lvdsrx1");
	pr_err("%s %s\n",__func__, lvds->sd.name); 

	lvds->pads[TW8842_LVDSRX1_SINK].flags = MEDIA_PAD_FL_SINK;
	lvds->pads[TW8842_LVDSRX1_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;


	ret = media_entity_pads_init(&lvds->sd.entity,
				     TW8842_LVDSRX1_NR_PADS, lvds->pads);
	if (ret)
		return ret;

    pr_debug("In %s success!\n",__func__);
	return 0;
}

void tw8842_lvdsrx1_cleanup(struct tw8842_lvdsrx1 *lvds)
{
	v4l2_device_unregister_subdev(&lvds->sd);
	media_entity_cleanup(&lvds->sd.entity);
	v4l2_ctrl_handler_free(&lvds->ctrl_hdl);
}

//=======================================================
// LVDS RX2
//=======================================================

/**
 * @see g_input_status
 *
 */
static int tw8842_lvdsrx2_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);
    int ret;
    
	if(state->is_dummy) {
	    *status = 0;
	}

	mutex_lock(&state->mutex);
	ret = tw8842_check_vdloss(state, TW8842_CSI2_LVDSRX2_SINK);
	if(ret) {
	    *status = V4L2_IN_ST_NO_SIGNAL;
	}	
	else {
	    tw8842_measure_init(state, TW8842_MEASURE_SRC_LVDSRX2);
	    ret = tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_LVDSRX2, 50);
	    *status = ret ? V4L2_IN_ST_NO_SIGNAL : 0;
	}
	mutex_unlock(&state->mutex);


	return 0;
}

/**
 * @see s_stream
 *
 */
static int tw8842_lvdsrx2_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);
	int ret;
	int test=0;

	bk_pr_debug("%s enable:%d\n", __func__, enable);

	lvds->streaming = enable;

	//Co-work with a patch on rcar_csi2_s_stream()
	if(enable)
		if(lvds->timings.bt.interlaced)
			test = tw8842_wait_dtv_field(state, TW8842_MEASURE_SRC_LVDSRX2, 
			    lvds->fi.interval.denominator == 2500 ? 1:0);

	//ret=tw8842_mipi_power(state, enable);
	if(enable) {
	    //tw8842_wait_1_frame(state, &lvds->fi);
		ret = tw8842_mipi_check_MipiOn(state);
		if(ret) {
			pr_err("ERROR on %s MIPI_ON failed\n",__func__);
			ret = -1;
		}
        //BKNote: Do not add prink on the release version
		//if(lvds->timings.bt.interlaced) {
		//    tw8842_print_dtv_field(state, TW8842_MEASURE_SRC_LVDSRX2, test);
        //}		
	}

	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @see g_frame_interval    VIDIOC_SUBDEV_G_FRAME_INTERVAL
 *
 * command
 *	v4l2-ctl -d /dev/v4l-subdev6 --get-subdev-fps 1
 */
static int tw8842_lvdsrx2_g_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_lvdsrx2 *dtv = tw8842_sd_to_lvdsrx2(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_from_internal100(fi, &dtv->fi);
	bk_pr_debug("In %s @%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator);

	return 0;
}
/**
 * @see s_frame_interval    VIDIOC_SUBDEV_S_FRAME_INTERVAL
 *
 * command:
 *	v4l2-ctl -d /dev/v4l-subdev6 --set-subdev-fps pad=1,fps=60
 *	v4l2-ctl -d /dev/v4l-subdev6 --set-subdev-fps pad=1,fps=59.94
 *
 *  or use @numerator/denominator on s_format
 *  For example, 
 *      media-ctl -V "'tw8842 4-0044 lvdsrx2':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *  In this case, ignore set_format routine.     
 */
static int tw8842_lvdsrx2_s_frame_interval(struct v4l2_subdev *sd,
				struct v4l2_subdev_frame_interval *fi)
{
	struct tw8842_lvdsrx2 *dtv = tw8842_sd_to_lvdsrx2(sd);

	if (!fi) {
		pr_err("%s EINVAL\n", __func__);
		return -EINVAL;
	}

    tw8842_convert_fps_to_internal100(&dtv->fi, fi);
	bk_pr_debug("In %s @%d/%d->%d/%d\n", __func__,
		fi->interval.numerator,
		fi->interval.denominator,
		dtv->fi.interval.numerator,
		dtv->fi.interval.denominator);

	return 0;
}


/**
 * @see s_dv_timings    VIDIOC_S_DV_TIMINGS
 *
 * command: 
 *	v4l2-ctl -d /dev/v4l-subdev6 --set-dv-bt-timings index=[0..9]
 * 
 *  to get index, use
 *      v4l2-ctl -d /dev/v4l-subdev6 --list-dv-timings 1
 */
static int tw8842_lvdsrx2_s_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);
	int ret;

	if (!timings)
		return -EINVAL;

	if (v4l2_match_dv_timings(&lvds->timings, timings, 0, false)) {
		bk_pr_debug("%s match\n",__func__);
		lvds->s_dv_timings = 1;
		return 0;
    }		

	if (!v4l2_valid_dv_timings(timings, &tw8842_dtv_timings_cap,
				   NULL, NULL)) {
        bk_pr_err("%s:%d exit\n",__func__,__LINE__);				    
		return -ERANGE;
    }
    
	mutex_lock(&state->mutex);

	ret = tw8842_dtv_check_video_timings(state, timings);
	if (ret)
		goto error;

	lvds->timings = *timings;
    lvds->s_dv_timings = 1;
	mutex_unlock(&state->mutex);

	return 0;

error:
	mutex_unlock(&state->mutex);
	return ret;
}

/**
 * @g_dv_timings    VIDIOC_G_DV_TIMINGS
 *
 * command: 
 *  v4l2-ctl -d /dev/v4l-subdev6 --get-dv-timings
 *
 */
static int tw8842_lvdsrx2_g_dv_timings(struct v4l2_subdev *sd,
				     struct v4l2_dv_timings *timings)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);

	mutex_lock(&state->mutex);
	*timings = lvds->timings;
	mutex_unlock(&state->mutex);

	return 0;
}

/**
 * @see query_dv_timings VIDIOC_QUERY_DV_TIMINGS
 * 
 * command
 *   v4l2-ctl -d /dev/v4l-subdev6 --query-dv-timings
 *
 * Note: Do not update rx->timings
 * Use below command if you want to use the QUERYed value
 *   v4l2-ctl -d /dev/v4l-subdev6 --set-dv-bt-timings query	
 */
static int tw8842_lvdsrx2_query_dv_timings(struct v4l2_subdev *sd,
					 struct v4l2_dv_timings *timings)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);
	u8 double_clock;
	int ret;

	pr_debug("In %s\n", __func__);

	if (!timings)
		return -EINVAL;

	if(state->is_dummy) {
	    // fill_dv_timings without pixelclock
		ret = tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_LVDSRX2_SINK, timings);
		return ret;
	}

	memset(timings, 0, sizeof(struct v4l2_dv_timings));

	if(tw8842_check_vdloss(state, TW8842_CSI2_LVDSRX2_SINK)) {
		pr_debug("%s VDLoss\n", __func__);
		return -ENOLINK;
	}

	tw8842_measure_init(state, TW8842_MEASURE_SRC_LVDSRX2);
	if (tw8842_measure_start_wait(state, TW8842_MEASURE_SRC_LVDSRX2, 50)) {
		pr_debug("%s No Signal\n", __func__);
		return -ENOLINK;
	}

	timings->type = V4L2_DV_BT_656_1120;
	lvds->double_clocked = 0;
	/* update timings */
	ret = tw8842_measure_read_lvds(state, TW8842_MEASURE_SRC_LVDSRX2, timings, &double_clock);
	if(ret)
	    return ret;
	    
	if(double_clock)
		lvds->double_clocked =1;
	
	return 0;
}

static const struct v4l2_subdev_video_ops tw8842_video_ops_lvdsrx2 = {
	.g_input_status = tw8842_lvdsrx2_g_input_status,
	.s_stream = tw8842_lvdsrx2_s_stream,
	.g_pixelaspect = tw8842_dtv_g_pixelaspect, /*common*/
    .g_frame_interval = tw8842_lvdsrx2_g_frame_interval,
    .s_frame_interval = tw8842_lvdsrx2_s_frame_interval,	
	.s_dv_timings = tw8842_lvdsrx2_s_dv_timings,
	.g_dv_timings = tw8842_lvdsrx2_g_dv_timings,
	.query_dv_timings = tw8842_lvdsrx2_query_dv_timings,
};

/**
 * @see enum_mbus_code
 */ 
static int tw8842_lvdsrx2_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_pad_config *cfg,
				  struct v4l2_subdev_mbus_code_enum *code)
{
    bk_pr_debug("%s pad:%d index:%d code:0x%x which:0x%x\n",
        __func__, code->pad, code->index, code->code, code->which);

    if(code->index)
        return -EINVAL;
    code->code = MEDIA_BUS_FMT_RGB888_1X24;	
    
	return 0;
}

/**
 * @see get_fmt
 *
 * Command
 *  media-ctl --get-v4l2 "'tw8842 4-0044 lvdsrx2':0"
 *  media-ctl --get-v4l2 "'tw8842 4-0044 lvdsrx2':1"
 *
 * If pad is 0, it reads sil9135, and lvdsrx2.
 */
static int tw8842_lvdsrx2_get_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);
	struct v4l2_mbus_framefmt *mbusformat;
	int ret;

	bk_pr_debug("%s %s pad:%d\n",
			__func__,
			sdformat->which ? "Active":"Try",
			sdformat->pad);


	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	} 

	if (sdformat->pad == TW8842_LVDSRX2_SINK) {

		if(state->is_dummy) {
			return 0;
        }			
        ret = sil9135_get_format(state, DAUGHTER_CARD_B, sdformat);
        if(ret) {
            bk_pr_debug("Err %s sil9135_get_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }
        //check code,width,height and VDLoss
		ret = tw8842_lvdsrx2_check_format(state, sdformat);
		if(ret) {
            bk_pr_debug("Err %s tw8842_lvdsrx2_check_format\n",__func__);
            memset(sdformat, 0, sizeof(struct v4l2_subdev_format));
            return 0;
        }
        return 0;

	}
	

	if (sdformat->pad != TW8842_LVDSRX2_CSI2_SOURCE)
		return -EINVAL;

	sdformat->format = lvds->format;

	return 0;
}

/**
 * propagete lvdsrx2 to tx
 */
static int tw8842_lvdsrx2_propagate_to_csi2(struct tw8842_lvdsrx2 *dtv)
{
    struct tw8842_state *state = tw8842_lvdsrx2_to_state(dtv);
	struct tw8842_csi2 *tx = &state->tx;
	struct v4l2_subdev *sd = &tx->sd;

    tx->format  = dtv->format;
	tx->timings = dtv->timings;  
	tx->fi      = dtv->fi;
	tx->meas    = dtv->meas;

    tw8842_print_dtv_info("propagate",state,&tx->format,&tx->timings,&tx->fi);

	return tw8842_csi2_set_pixelrate(sd, tx->timings.bt.pixelclock);
}

/**
 * @see set_fmt
 *
 * command
 *  media-ctl -V "'tw8842 4-0044 lvdsrx2':0 [fmt:RGB888_1X24/1280x720 field:none]"
 *  media-ctl -V "'tw8842 4-0044 lvdsrx2':1 [fmt:RGB888_1X24/1280x720 field:none]"
 *
 * if pad is 0, it updates SIL9135, lvdsrx2. 

 * if you executed tw8842_lvdsrx2_s_dv_timings(), it using lvds->timings.bt.
 * else, it uses lvds->format and lvds->fi(fps) to find out lvds->timings.bt.
 * If it successed, it updates the scaler(1080P Panel), and propagete info to tx.
 *
 * If you using @n/d notation on media-ctl command,
 *  the media-ctl executes set_fmt first, and then executes s_frame_interval.
 * So, execute twice. For example
 *  media-ctl -V "'tw8842 4-0044 lvdsrx2':1 [fmt:RGB888_1X24/1280x720 field:none @1/60]"
 *  media-ctl -V "'tw8842 4-0044 lvdsrx2':1 [fmt:RGB888_1X24/1280x720 field:none]"
 */
static int tw8842_lvdsrx2_set_format(struct v4l2_subdev *sd,
				   struct v4l2_subdev_pad_config *cfg,
				   struct v4l2_subdev_format *sdformat)
{
	struct tw8842_lvdsrx2 *lvds = tw8842_sd_to_lvdsrx2(sd);
	struct tw8842_state *state = tw8842_lvdsrx2_to_state(lvds);
	struct v4l2_mbus_framefmt *mbusformat;
	struct v4l2_dv_timings timings;
	struct v4l2_bt_timings *bt;
	int sd_p, bt_p;		
	int ret;

	if(sdformat->which==V4L2_SUBDEV_FORMAT_TRY)
		pr_debug("%s try_fmt %dx%d code:0x%x\n",
			__func__,
			cfg->try_fmt.width, cfg->try_fmt.height,
			cfg->try_fmt.code);
	else
		pr_debug("%s Active pad:%d %dx%d code:0x%x field:0x%x\n",
			__func__,
			sdformat->pad,
			sdformat->format.width, sdformat->format.height,
			sdformat->format.code,
			sdformat->format.field);

	if (sdformat->which == V4L2_SUBDEV_FORMAT_TRY) {
		mbusformat = v4l2_subdev_get_try_format(sd, cfg, sdformat->pad);
		sdformat->format = *mbusformat;
		return 0;
	}

	if (sdformat->pad == TW8842_LVDSRX2_SINK) {
        if(sdformat->format.code != MEDIA_BUS_FMT_RGB888_1X24) {
            bk_pr_err("Err %s support only MEDIA_BUS_FMT_RGB888_1X24\n",__func__);
        }
        
        ret = tw8842_init_sil9135(state, DAUGHTER_CARD_B, 
            sdformat->format.code == MEDIA_BUS_FMT_RGB888_1X24 ? 
		        SIL9135_MODE_RGB24 : SIL9135_MODE_YUV16);
        ret = tw8842_wait_sil9135_format(state, DAUGHTER_CARD_B, &sdformat->format);

        tw8842_setup_dtv_regs(state, DAUGHTER_CARD_B, &sdformat->format);

	    ret = tw8842_check_vdloss_wait(state,TW8842_CSI2_LVDSRX2_SINK, 333);
	    if(ret) {
	        bk_pr_err("tw8842_check_vdloss_wait(,TW8842_CSI2_LVDSRX2_SINK,) failed..\n");
	    } 
        
        return 0;
	}
			
			
	if (sdformat->pad != TW8842_MIPIRX_CSI2_SOURCE)
		return -EINVAL;


    lvds->format = sdformat->format; /* save */
    
    if(sdformat->format.field == V4L2_FIELD_INTERLACED 
    || sdformat->format.field == V4L2_FIELD_ALTERNATE) {
        if(sdformat->format.width==1440) {  
            lvds->double_clocked =1;
            lvds->format.width = 720;
        }            
    }        

	if(lvds->s_dv_timings) {
		lvds->s_dv_timings = 0;
		/*Note: use rx->timings that updated on s_dv_timings() */
		bk_pr_debug("%s Note dtv->s_dv_timings. %lldHz\n",__func__,lvds->timings.bt.pixelclock);

        bt = &lvds->timings.bt;
        sd_p = lvds->format.field == V4L2_FIELD_NONE ? 1 : 0;
        bt_p = bt->interlaced ? 0 : 1; /*  */
			
	    if(lvds->format.width != bt->width
	    || lvds->format.height != bt->height
	    || sd_p != bt_p)
		    bk_pr_debug("Warning %s Conflict %dx%d%s <-> bt:%dx%d%s\n",
			    __func__,
			    lvds->format.width, lvds->format.height, sd_p ? "P":"I",
			    bt->width, bt->height, bt_p ? "P":"I");				
	}
	else {
		ret=tw8842_dtv_fill_dv_timings(state, TW8842_CSI2_LVDSRX2_SINK, &timings);	
		if(ret) {
			bk_pr_debug("Debug %s Fail tw8842_dtv_fill_dv_timings(,TW8842_CSI2_LVDSRX2_SINK,)\n",__func__);
			lvds->timings = timings;			
			/* Note: 
			   media-ctl -V "'tw8842 4-0044 mipirx':1 [fmt:UYVY8_1X16/1280x720 field:none @1/60]"
			   On the upper command, media-ctl executes set_format first, 
			   and then execute s_frame_interval when set_format() has return 0. 
			   Return 0 for the future action, ex, s_frame_interval */
			return 0; 
		}		
		lvds->timings = timings; /* save */
	}


	tw8842_setup_lvdsrx_polarity(state, 1/*means TW8842_CSI2_LVDSRX2_SINK*/, &lvds->timings.bt);
    tw8842_measure_read_start_value(state, TW8842_CSI2_LVDSRX2_SINK, &lvds->meas);
	tw8842_setup_scaler_regs(state, TW8842_CSI2_LVDSRX2_SINK);
	tw8842_lvdsrx2_propagate_to_csi2(lvds);

	return 0;
}

static const struct v4l2_subdev_pad_ops tw8842_pad_ops_lvdsrx2 = {
	.enum_mbus_code = tw8842_lvdsrx2_enum_mbus_code,
	.get_fmt = tw8842_lvdsrx2_get_format,
	.set_fmt = tw8842_lvdsrx2_set_format,
	.dv_timings_cap = tw8842_dtv_dv_timings_cap,	/*common*/
	.enum_dv_timings = tw8842_dtv_enum_dv_timings,	/*common*/
};

static const struct v4l2_subdev_ops tw8842_ops_lvdsrx2 = {
	.video = &tw8842_video_ops_lvdsrx2,
	.pad = &tw8842_pad_ops_lvdsrx2,
};


int tw8842_lvdsrx2_init(struct tw8842_state *state, struct tw8842_lvdsrx2 *lvds)
{
	static const struct v4l2_dv_timings cea1280x720 =
		V4L2_DV_BT_CEA_1280X720P60;
	int ret;

	lvds->timings = cea1280x720;
	lvds->format.width = lvds->timings.bt.width;
	lvds->format.height = lvds->timings.bt.height;
	lvds->format.code = MEDIA_BUS_FMT_RGB888_1X24; 
	lvds->format.field = V4L2_FIELD_NONE;
	lvds->format.colorspace = V4L2_COLORSPACE_REC709;
	lvds->aspect_ratio.numerator = 16;
	lvds->aspect_ratio.denominator = 9;
	lvds->s_dv_timings = 0;
	lvds->double_clocked = 0;
	lvds->streaming = false;

	tw8842_subdev_init(&lvds->sd, state, &tw8842_ops_lvdsrx2,
			    MEDIA_ENT_F_IO_DTV, "lvdsrx2");
	pr_err("%s %s\n",__func__, lvds->sd.name); 

	lvds->pads[TW8842_LVDSRX2_SINK].flags = MEDIA_PAD_FL_SINK;
	lvds->pads[TW8842_LVDSRX2_CSI2_SOURCE].flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&lvds->sd.entity,
				     TW8842_LVDSRX2_NR_PADS, lvds->pads);
	if (ret)
		return ret;

    pr_debug("In %s success!\n",__func__);
	return 0;
}

void tw8842_lvdsrx2_cleanup(struct tw8842_lvdsrx2 *lvds)
{
	v4l2_device_unregister_subdev(&lvds->sd);
	media_entity_cleanup(&lvds->sd.entity);
	v4l2_ctrl_handler_free(&lvds->ctrl_hdl);
}



