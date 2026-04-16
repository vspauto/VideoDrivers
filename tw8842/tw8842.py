#!/usr/bin/env python
#
# execute tw8842
#
# (C) 2020 Brian Kang <brian.kang.ry@renesas.com>
#
# parameters
#   input=[afe|mipirx|dtva|dtvb|lvdsrx1|lvdsrx2] default=dtvb
#   video=[480i|480p|720p|1080p]    default=720p
#   pixel=[rgb|uyvy]    default=uyvy
#   fps=[1/60|1/30|100/5994]    default=1/60
#   lane=[1|2|3|4] default=2
#
# input=dtvb video=720p fps=1/60 pixel=uyvy lane=2


import os
import sys
#import argparse

def usage():
    print "parameters"
    print "  input=[afe|mipirx|dtva|dtvb|lvdsrx1|lvdsrx2] default=dtvb"
    print "  video=[480i|480p|567i|576p|720p|1080p] default=720p."
    print "  video=[ntsc|pal] on AFE. it can skip pixel,fps,lane"
    print "  pixel=[rgb|uyvy] default=uyvy"
    print "  fps=[1/60|1/30|100/5994|60|59.94] default=1/60"
    print "  lane=[1|2|3|4] default=2"
    print "  dv=[0|..|9] "
    print "  -DEBUG  enable dmesg -c"
    print "  -EXE execute commands. else, print commands"
    print ""

def print_dv_index():
    print "dv index"
    print "0:480P59_94"
    print "1:576P50"
    print "2:720P60"
    print "3:720P59_94"
    print "4:1080P60"
    print "5:480I30"
    print "6:576I25"
    print "7:720P30_37M"
    print "8:720P30"
    print "9:1080P30"
    print ""
        
def usable_combination():
    print "combination"
    print "afe"
    print "    ntsc    uyvy 1  fps=30"
    print "    pal     uyvy 1  fps=30"
    print "mipirx"
    print "    480i    uyvy (1)  fps=30"
    print "    576i    uyvy (1)  fps=25"
    print "    480p    uyvy 1/2    rgb 1/2/3"
    print "    720p    uyvy 1/2/4  rgb 2/3/4"
    print "    1080p   uyvy 2/4    rgb 3/4"
    print "dtva/dtvb"
    print "    480i    uyvy 1  fps=30"
    print "    576i    uyvy 1  fps=25"
    print "    480p    uyvy 1/2/4  rgb 1/2/3/4 fps=60"
    print "    576p    uyvy 1/2/4  rgb 1/2/3/4 fps=50"
    print "    720p    uyvy 1/2/4  rgb 2/3/4 fps=60"
    print "    1080p   uyvy 2/4    rgb 3/4 fps=60"
    print "    720p30  uyvy 1/2/4  rgb 1/2/3/4 fps=30"
    print "    1080p30 uyvy 1/2/4  rgb 2/3/4 fps=30"
    print "lvdsrx1"
    print "    480p    rgb 1/2/3/4 fps=60"
    print "    576p    rgb 1/2/3/4 fps=50"
    print "    720p    rgb 2/3/4   fps=60"
    print "    1080p   rgb (3)/(4) fps=60"
    print "lvdsrx2"
    print "    480p    rgb 1/2/3/4 fps=60"
    print "    576p    rgb 1/2/3/4 fps=50"
    print "    720p    rgb 2/3/4   fps=60"
    print "    1080p   rgb 3/4     fps=60"
    print ""

def usable_switch():
    print "          SW1 SW2 SW3 SW4 J8"
    print "cvbs      --- --- --- --- ---"            
    print "mipirx    --- --- --- --- 3.3V"
    print "dtva8     --- --- --- --- GND"
    print "dtva16    --- --- ON  --- GND"
    print "dtva24    --- --- ON  ON  GND"            
    print "dtvb8     --- --- --- --- ---"
    print "dtvb16    --- ON  --- --- ---"
    print "dtvb24    ON  ON  --- --- ---"
    print "lvdsrx1   --- ON  --- OFF ---"
    print "lvdsrx2   --- --- --- --- ---"
    print "DTVA&B 16 OFF ON  ON  OFF GND"
    print ""
    
# Yocto do not have tty, termios
#def getchar():
#   #Returns a single character from standard input
#   import tty, termios, sys
#   fd = sys.stdin.fileno()
#   old_settings = termios.tcgetattr(fd)
#   try:
#      tty.setraw(sys.stdin.fileno())
#      ch = sys.stdin.read(1)
#   finally:
#      termios.tcsetattr(fd, termios.TCSADRAIN, old_settings)
#   return ch
   

def main():
    if os.name == 'nt':  # noqa
        print("OS nt")
    elif os.name == 'posix':
        print("OS posix")
    else:
        print("OS {}".format(sys.platform))  
     
    #-------------------------    
    #for arg in sys.argv[1:]:
    #    print arg
    #print "-----------"
    
    s_input = "dtvb"
    s_video = "720p"
    s_pixel = "uyvy"
    s_fps   = "1/60"
    s_fps_oneword = "60"
    s_lane  = "2"
    s_dv = "invalid"
    
    command_on = 0
    debug_on = 0
    
    subdev_source_num = 1
    tx_input_num = 3
    cmd_pixel = "UYVY8_1X16"
    cmd_lane = "3"
    cmd_video = "1280x720"
    cmd_field = "none"    
    device_node = "/dev/v4l-subdev4"
    
    if len(sys.argv) == 1:
            usage()
            return
    #print("type any key....");            
    #if os.name == 'nt':
    #    char = msvcrt.getch()
    #elif os.name == 'posix':        
    #    char = getch.getch()
    #char = getchar()
    #print("char={}".format(char))        
                   
    for arg in sys.argv[1:]:
        if "-h" == arg or "-help" == arg:
            usage()
            usable_combination()
            usable_switch()
            print_dv_index()
            return
            
        if "input=" in arg:
            s_input = arg[6:] 
        if "video=" in arg:
            s_video = arg[6:] 
        if "pixel=" in arg:
            s_pixel = arg[6:] 
        if "fps=" in arg:
            s_fps = arg[4:] 
        if "lane=" in arg:
            s_lane = arg[5:] 
        if "dv=" in arg:
            s_dv = arg[3:]             
        if "-DEBUG" in arg:
            debug_on = 1 
        if "-EXE" in arg:
            command_on = 1 

    #----user input-----------
    if s_dv != "invalid":
        print("user input={} video={} pixel={} fps={} lane={} dv={}"\
            .format(s_input,s_video,s_pixel,s_fps,s_lane,s_dv))
    else:                         
        print("user input={} video={} pixel={} fps={} lane={}"\
            .format(s_input,s_video,s_pixel,s_fps,s_lane))

    #----------------
    # check input
    if    "afe" == s_input:
        tx_input_num = 0
        subdev_source_num = 2
        device_node = "/dev/v4l-subdev1"
    elif "mipirx" == s_input:
        tx_input_num = 1
        device_node = "/dev/v4l-subdev2"
    elif "dtva" == s_input:
        tx_input_num = 2
        device_node = "/dev/v4l-subdev3"
    elif "dtvb" == s_input:
        tx_input_num = 3
        device_node = "/dev/v4l-subdev4"
    elif "lvdsrx1" == s_input:
        tx_input_num = 4
        device_node = "/dev/v4l-subdev5"
    elif "lvdsrx2" == s_input:
        tx_input_num = 5
        device_node = "/dev/v4l-subdev6"
    else:
        print("Invalid input={}".format(s_input))
        usage()
        return
        
        
    #----------------
    # ntsc pal        
    if "ntsc" == s_video:
        if "afe" != s_input:    
            print("ntsc need afe")
            return
        s_video = "480i"
        s_pixel = "uyvy"
        s_fps = "30"
        s_lane = "1"
    if "pal" == s_video:
        if "afe" != s_input:    
            print("pal need afe")
            return
        s_video = "576i"
        s_pixel = "uyvy"
        s_fps = "25"    
        s_lane = "1"
        
    #----------------
    # check video
    if    "480i" == s_video:
        cmd_video = "720x480"
        cmd_field = "interlaced"
    elif "480p" == s_video:
        cmd_video = "720x480"
        cmd_field = "none"
    elif "576i" == s_video:
        cmd_video = "720x576"
        cmd_field = "interlaced"
    elif "576p" == s_video:
        cmd_video = "720x576"
        cmd_field = "none"
    elif "720p" == s_video:
        cmd_video = "1280x720"
        cmd_field = "none"
    elif "1080p" == s_video:
        cmd_video = "1920x1080"
        cmd_field = "none"
    else:
        print("Invalid video={}".format(s_video))
        usage()
        return
            
    #----------------
    # check pixel
    if    "rgb" == s_pixel:
        cmd_pixel = "RGB888_1X24"
    elif "uyvy" == s_pixel:
        cmd_pixel = "UYVY8_1X16"
    elif "yuv" == s_pixel:
        s_pixel = "uyvy"
        cmd_pixel = "UYVY8_1X16"
    else:
        print("Invalid pixel={}".format(s_pixel))
        usage()
        return
        
    #----------------
    # check fps    
    loc = s_fps.find('/')
    if loc != -1:
        s_numerator = s_fps[:loc]
        s_denominator = s_fps[loc+1:]

        numerator = int(s_numerator)        
        denominator = int(s_denominator)

        s_fps_oneword = str(float(denominator) / float(numerator))
        loc = s_fps_oneword.find('.')
        if loc == -1:
            print("Something Wrong");
            return
        length = len(s_fps_oneword)
        #print("loc={} length={}".format(loc,length))
        if length == (loc+2):
            if s_fps_oneword[loc+1:]=="0":
                s_fps_oneword = s_fps_oneword[:loc]               
    else:    
        loc = s_fps.find('.')
        if loc != -1:            
            length = len(s_fps)
            if (loc+1) == length:
                print("Err invalid float point")
                return
            s_denominator = s_fps[:loc] + s_fps[loc+1:]
            numerator = 10
            for x  in range(length-loc-2):
                numerator = numerator * 10
            s_numerator = str(numerator)
            s_fps_oneword = s_fps
        else:
            s_numerator = "1"
            s_denominator = s_fps
            s_fps_oneword = s_fps
                       
    numerator = int(s_numerator)        
    denominator = int(s_denominator)
    #print("s_fps_oneword={}".format(s_fps_oneword))
    #return
    
    #----------------
    # check lane
    lane = int(s_lane)
    if lane == 1:
        cmd_lane = "1"
    elif lane == 2:
        cmd_lane = "3"
    elif lane == 3:
        cmd_lane = "7"
    elif lane == 4:
        cmd_lane = "15"
    else:                                   
        print("Invalid lane={}".format(lane))
        usage()    
        return

    #----------------
    # result is
    #print("input={} video={} field={} pixel={} fps={}/{} lane={}".format(\
    #    s_input,cmd_video,cmd_field,s_pixel,numerator,denominator,lane))

    #---------------------------
    # check invalid combinations
    if tx_input_num == 0:
        if s_video != "480i" and s_video != "576i":
            print("afe support only 480i(ntsc) or 576i(pal)")
            return       
        if lane != 1:
            print("afe support only 1 lane")
            return       
        if cmd_pixel == "RGB888_1X24":
            print("afe can not support rgb(RGB888_1X24)")
            return       
                    
    if  tx_input_num == 4 or tx_input_num == 5:
        if cmd_pixel == "UYVY8_1X16":
            print("lvdsrx1 or lvdsrx2 support only rgb(RGB888_1X24)")
            return       

    if s_video == "480i":
        if lane != 1:
            print("{} support only 1 lane".format(s_video))
            return       
        if denominator != 30:
            print("480i need fps=30")
            
        if "mipirx" == s_input:
            print("mipirx do not support 480i")                    
            print("Do you want to test ? [N/y]")
            char = sys.stdin.read(1)
            if char == 'y' or char == 'Y':
                pass
            else:
                return                       
            

    if s_video == "576i":
        if lane != 1:
            print("{} support only 1 lane".format(s_video))
            return       
        if denominator != 25:
            print("576i need fps=25")

        if "mipirx" == s_input:
            print("mipirx do not support 576i")                    
            print("Do you want to test ? [N/y]")
            char = sys.stdin.read(1)
            if char == 'y' or char == 'Y':
                pass
            else:
                return                       

    if s_video == "480p":
        if denominator != 60:
            print("480p need fps=60")
            return

        if "mipirx" == s_input and lane == 4:
            print("mipirx do not have 480P 4Lane table")
            print("Do you want to test ? [N/y]")
            char = sys.stdin.read(1)
            if char == 'y' or char == 'Y':
                pass
            else:
                return                       

    if s_video == "576p":
        if denominator != 50:
            print("576p need fps=50")
            return
        if "mipirx" == s_input:
            print("mipirx do not have 576p table".format(s_video))
            print("Do you want to test ? [N/y]")
            char = sys.stdin.read(1)
            if char == 'y' or char == 'Y':
                pass
            else:
                return                       

    if cmd_pixel == "UYVY8_1X16":
        if lane == 3:
            print("uyvy(UYVY8_1X16) can not support 3 lane")
            return
    
    if s_video == "720p":
        if denominator == 30:
            pass    
        else:
            if cmd_pixel == "RGB888_1X24" and lane == 1:
                print("720P can not support RGB1")
                return            

    if s_video == "1080p":
        if  tx_input_num == 4:
            print("lvdsrx1 does not support 1080p RGB{}".format(lane))
            print("Do you want to test ? [N/y]")
            char = sys.stdin.read(1)
            if char == 'y' or char == 'Y':
                pass
            else:
                return       

        if denominator == 30:
            if lane == 1:
                if cmd_pixel == "RGB888_1X24":
                    print("1080P30 RGB can not support 1lane")
                    return            
            
        else:
            if lane == 1:
                print("1080P can not support 1lane")
                return            
            if lane == 2 and cmd_pixel == "RGB888_1X24":
                print("1080P RGB can not support 2lane")
                return            

                                
    #----execute-----------
    if s_dv != "invalid":
        print("exec input={} video={} pixel={} fps={} lane={} dv={}"\
            .format(s_input,s_video,s_pixel,s_fps,s_lane,s_dv))
    else:                         
        print("exec input={} video={} pixel={} fps={} lane={}"\
            .format(s_input,s_video,s_pixel,s_fps,s_lane))
            
    #---------------------------        
    # print commands 
    if command_on == 0:
        if debug_on:
            print("dmesg -c")
        print("media-ctl -r")
        print("media-ctl -l \"'rcar_csi2 feaa0000.csi2':1-> 'VIN0 output':0 [1]\"")
        print("media-ctl -l \"'tw8842 4-0044 {}':{}-> 'tw8842 4-0044 tx':{} [9]\""\
            .format(s_input,subdev_source_num,tx_input_num))
        print("v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '{} -> 6 [1]'".format(tx_input_num))
        print("v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '{} -> 6 [1]'".format(tx_input_num))
        print("v4l2-ctl -d  /dev/v4l-subdev7 --g-routing")
        if debug_on:
            print("dmesg -c")
        print("v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '4 {}'".format(cmd_lane))
        print("v4l2-ctl -d  /dev/v4l-subdev7 --s-mbus '4 {}'".format(cmd_lane))
        print("")
        if s_input == "afe":
            if debug_on:
                print("v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard")
            if s_video == "576i":
                print("v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal")
            else:
                print("v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc")
            if debug_on:                
                print("v4l2-ctl -d /dev/v4l-subdev1 --get-standard")
        else:
            print("media-ctl --get-v4l2 \"'tw8842 4-0044 {}':0\"".format(s_input))
            print("media-ctl -V \"'tw8842 4-0044 {}':0 [fmt:{}/{} field:{}]\""\
                .format(s_input,cmd_pixel,cmd_video,cmd_field))
            print("media-ctl --get-v4l2 \"'tw8842 4-0044 {}':0\"".format(s_input))
            if debug_on:
                print("dmesg -c")
            print("")    
            print("v4l2-ctl -d {} --set-subdev-fps pad={},fps={}"\
                .format(device_node,subdev_source_num,s_fps_oneword))
            #print("media-ctl -V \"'tw8842 4-0044 {}':1 [fmt:{}/{} field:{} @{}/{}]\""\
            #    .format(s_input,cmd_pixel,cmd_video,cmd_field,numerator,denominator))
            if s_dv != "invalid":
                print("v4l2-ctl -d {} --set-dv-bt-timings index={}".format(device_node, s_dv))
            print("media-ctl -V \"'tw8842 4-0044 {}':{} [fmt:{}/{} field:{}]\""\
                .format(s_input,subdev_source_num,cmd_pixel,cmd_video,cmd_field))
            if debug_on:
                print("dmesg -c")
            print("")
            #print("media-ctl --get-v4l2 \"'tw8842 4-0044 {}':0\"".format(s_input))                
                
        print("")
        print("media-ctl -V \"'tw8842 4-0044 tx':6 [fmt:{}/{} field:{}]\""\
            .format(cmd_pixel,cmd_video,cmd_field))
        print("media-ctl -V \"'rcar_csi2 feaa0000.csi2':1 [fmt:{}/{} field:{}]\""\
            .format(cmd_pixel,cmd_video,cmd_field))
        if debug_on:
            print("dmesg -c")
        print("")
        if "interlaced" in cmd_field:
            print("gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink")
        else:
            print("gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink")
        return        

    #---------------------------
    #execute commands
    command = "ls -al"          
    if debug_on:
        command = "dmesg -c"
        os.system(command)
        
    command = "media-ctl -r"
    os.system(command)
    command = "media-ctl -l \"'rcar_csi2 feaa0000.csi2':1-> 'VIN0 output':0 [1]\""
    os.system(command)
    command = "media-ctl -l \"'tw8842 4-0044 {}':{}-> 'tw8842 4-0044 tx':{} [9]\""\
        .format(s_input,subdev_source_num,tx_input_num)
    os.system(command)
    command = "v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '{} -> 6 [1]'".format(tx_input_num)
    os.system(command)
    command = "v4l2-ctl -d  /dev/v4l-subdev7 --s-routing '{} -> 6 [1]'".format(tx_input_num)
    os.system(command)
    command = "v4l2-ctl -d  /dev/v4l-subdev7 --g-routing"
    os.system(command)
    if debug_on:
        command = "dmesg -c"
        os.system(command)
        
    command = "v4l2-ctl -d  /dev/v4l-subdev0 --s-mbus '4 {}'".format(cmd_lane)
    os.system(command)
    command = "v4l2-ctl -d  /dev/v4l-subdev7 --s-mbus '4 {}'".format(cmd_lane)
    os.system(command)
    
    if s_input == "afe":
        if debug_on:
            command = "v4l2-ctl -d /dev/v4l-subdev1 --get-detected-standard"
            os.system(command)
        if s_video == "576i":
            command = "v4l2-ctl -d /dev/v4l-subdev1 --set-standard pal"
        else:
            command = "v4l2-ctl -d /dev/v4l-subdev1 --set-standard ntsc"
        os.system(command)            
        if debug_on:
            command = "v4l2-ctl -d /dev/v4l-subdev1 --get-standard"
            os.system(command)
    else:        
        #command = "media-ctl --get-v4l2 \"'tw8842 4-0044 {}':0\"".format(s_input)
        #os.system(command)
        command = "media-ctl -V \"'tw8842 4-0044 {}':0 [fmt:{}/{} field:{}]\""\
            .format(s_input,cmd_pixel,cmd_video,cmd_field)
        os.system(command)
        if debug_on:
            command = "dmesg -c"
            os.system(command)
        command = "media-ctl --get-v4l2 \"'tw8842 4-0044 {}':0\"".format(s_input)
        os.system(command)
        if debug_on:
            command = "dmesg -c"
            os.system(command)
            
        command = "v4l2-ctl -d {} --set-subdev-fps pad={},fps={}"\
            .format(device_node,subdev_source_num,s_fps_oneword)        
        #command = "media-ctl -V \"'tw8842 4-0044 {}':1 [fmt:{}/{} field:{} @{}/{}]\""\
        #   .format(s_input,cmd_pixel,cmd_video,cmd_field,numerator,denominator)
        os.system(command)

        if s_dv != "invalid":
            command = "v4l2-ctl -d {} --set-dv-bt-timings index={}"\
                .format(device_node, s_dv)
            os.system(command)        
        
        command = "media-ctl -V \"'tw8842 4-0044 {}':{} [fmt:{}/{} field:{}]\""\
            .format(s_input,subdev_source_num,cmd_pixel,cmd_video,cmd_field)
        os.system(command)
        if debug_on:
            command = "dmesg -c"
            os.system(command)


        #command = "media-ctl --get-v4l2 \"'tw8842 4-0044 {}':0\"".format(s_input)
        #os.system(command)

            
    command = "media-ctl -V \"'tw8842 4-0044 tx':6 [fmt:{}/{} field:{}]\""\
        .format(cmd_pixel,cmd_video,cmd_field)
    os.system(command)
    #test execute twice ? Working!!!!!!!!!!!!!!!
    #command = "media-ctl -V \"'tw8842 4-0044 tx':6 [fmt:{}/{} field:{}]\""\
    #    .format(cmd_pixel,cmd_video,cmd_field)
    #os.system(command)

    command = "media-ctl -V \"'rcar_csi2 feaa0000.csi2':1 [fmt:{}/{} field:{}]\""\
        .format(cmd_pixel,cmd_video,cmd_field)
    os.system(command)
    if debug_on:
        command = "dmesg -c"
        os.system(command)
    if "interlaced" in cmd_field:
        command = "gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw, format=BGRA, interlace-mode=interleaved ! waylandsink"
    else:
        command = "gst-launch-1.0 v4l2src device=/dev/video0 io-mode=dmabuf ! waylandsink"
    os.system(command)



if __name__ == "__main__":
    main()
    
