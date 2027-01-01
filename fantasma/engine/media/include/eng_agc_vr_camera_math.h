#pragma once
/* Pure source/UV routing, shared with the host stereo invariants test.
 * mono_camera=-1: stereo; 0/1: that same camera AND its UV map to both eyes. */
static inline int eng_agc_camera_source(int eye,int swap,int mono_camera)
{
    return mono_camera==0 || mono_camera==1 ? mono_camera : eye ^ !!swap;
}
static inline void eng_agc_camera_uv(int camera,float u,float v,float *out_u,float *out_v)
{
    /* Keep bilinear samples inside their own half of the 1280x640 pair. */
    *out_u=(camera*640.0f+0.5f+u*639.0f)/1280.0f;
    *out_v=(0.5f+v*639.0f)/640.0f;
}

#include <math.h>
#include <string.h>
enum { ENG_AGC_CAMERA_NATIVE=0, ENG_AGC_CAMERA_RAW=1, ENG_AGC_CAMERA_RECTIFIED=2 };
typedef struct eng_agc_camera_calibration {
    float k[9];
    float eye[2][12]; /* row-major [R|b]: output-eye point -> rectified camera */
    int valid;
} eng_agc_camera_calibration;
static inline int eng_agc_camera_rotation_valid(const float r[9])
{
    for(int i=0;i<9;i++) if(!isfinite(r[i])) return 0;
    for(int i=0;i<3;i++) for(int j=0;j<3;j++) {
        float dot=0;for(int k=0;k<3;k++) dot+=r[i*3+k]*r[j*3+k];
        if(fabsf(dot-(i==j?1.0f:0.0f))>0.001f) return 0;
    }
    float det=r[0]*(r[4]*r[8]-r[5]*r[7])-r[1]*(r[3]*r[8]-r[5]*r[6])+r[2]*(r[3]*r[7]-r[4]*r[6]);
    return fabsf(det-1)<0.001f;
}
static inline int eng_agc_camera_calibrate(eng_agc_camera_calibration *c,const float k[9],
                                           const float rect[2][9],const float pose[2][7])
{
    memset(c,0,sizeof *c);
    for(int i=0;i<9;i++) if(!isfinite(k[i])) return 0;
    if(k[0]<100 || k[0]>1500 || k[4]<100 || k[4]>1500 || k[2]<1 || k[2]>639 || k[5]<1 || k[5]>639 ||
       fabsf(k[1])+fabsf(k[3])+fabsf(k[6])+fabsf(k[7])+fabsf(k[8]-1)>0.0001f) return 0;
    for(int e=0;e<2;e++) {
        if(!eng_agc_camera_rotation_valid(rect[e])) return 0;
        for(int i=0;i<7;i++) if(!isfinite(pose[e][i])) return 0;
        for(int i=0;i<3;i++) if(fabsf(pose[e][i])>1) return 0;
        const float x=pose[e][3],y=pose[e][4],z=pose[e][5],w=pose[e][6]; /* XYZW */
        if(fabsf(x*x+y*y+z*z+w*w-1)>0.001f) return 0;
        float r[9]={1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w),
                    2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w),
                    2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)};
        for(int row=0;row<3;row++) {
            for(int col=0;col<3;col++) {
                float v=0;for(int j=0;j<3;j++) v+=rect[e][row*3+j]*r[col*3+j];
                c->eye[e][row*4+col]=v;
            }
            float v=0;for(int j=0;j<3;j++) v-=c->eye[e][row*4+j]*pose[e][j];
            c->eye[e][row*4+3]=v;
        }
    }
    /* Both rectified cameras should have the same orientation in the eyes. */
    for(int row=0;row<3;row++) for(int col=0;col<3;col++)
        if(fabsf(c->eye[0][row*4+col]-c->eye[1][row*4+col])>0.01f) return 0;
    memcpy(c->k,k,sizeof c->k);c->valid=1;return 1;
}
static inline int eng_agc_camera_project(const eng_agc_camera_calibration *c,int camera,
                                         const float ray[3],float depth,float px[2])
{
    if(!c->valid || camera<0 || camera>1 || !isfinite(depth) || depth<0.25f || depth>10 ||
       !isfinite(ray[0]) || !isfinite(ray[1]) || !isfinite(ray[2]) || ray[2]>=-0.0001f) return 0;
    const float *m=c->eye[camera];float p[3];
    float scale=depth/-ray[2];
    for(int i=0;i<3;i++) p[i]=scale*(m[i*4]*ray[0]+m[i*4+1]*ray[1]+m[i*4+2]*ray[2])+m[i*4+3];
    if(p[2]<=0.0001f) return 0;
    px[0]=c->k[0]*p[0]/p[2]+c->k[2];px[1]=c->k[4]*p[1]/p[2]+c->k[5];
    return isfinite(px[0]) && isfinite(px[1]) && px[0]>=0 && px[0]<=639 && px[1]>=0 && px[1]<=639;
}
/* Invert a rectified pixel into the eye plane z=-depth. Mono drops translation,
 * so the same source camera gives the same angular image to both eyes. */
static inline int eng_agc_camera_plane(const eng_agc_camera_calibration *c,int camera,
                                       float pixel_x,float pixel_y,float depth,int mono,float eye[3])
{
    if(!c->valid || camera<0 || camera>1 || !isfinite(depth) || depth<0.25f || depth>10 ||
       !isfinite(pixel_x) || !isfinite(pixel_y) || pixel_x<0 || pixel_x>639 || pixel_y<0 || pixel_y>639) return 0;
    const float *m=c->eye[camera];
    float ray[3]={(pixel_x-c->k[2])/c->k[0],(pixel_y-c->k[5])/c->k[4],1},dir[3],origin[3];
    for(int i=0;i<3;i++) {
        dir[i]=m[i]*ray[0]+m[4+i]*ray[1]+m[8+i]*ray[2];
        origin[i]=mono?0:-(m[i]*m[3]+m[4+i]*m[7]+m[8+i]*m[11]);
    }
    if(dir[2]>=-0.0001f) return 0;
    float scale=(-depth-origin[2])/dir[2];
    if(!isfinite(scale) || scale<=0) return 0;
    for(int i=0;i<3;i++) eye[i]=origin[i]+scale*dir[i];
    return isfinite(eye[0]) && isfinite(eye[1]) && isfinite(eye[2]);
}

/* Forward camera mesh rotation, already in local eye coordinates. Mono must
 * use one source's matrix for BOTH eyes, just as it uses one source's pixels. */
static inline void eng_agc_camera_motion_rows(const float matrix[2][9],int enabled,
                                             int eye,int mono_camera,float out[3][3])
{
    memset(out,0,9*sizeof(float));out[0][0]=out[1][1]=out[2][2]=1;
    if(enabled)memcpy(out,matrix[eng_agc_camera_source(eye,0,mono_camera)],9*sizeof(float));
}
