#include "miniz.h"
#include "esp_flash.h"
#include "esp_crc.h"
#include "esp_rom_sys.h"
extern const uint8_t asset[] asm("_binary_approved_bin_start");
typedef struct {uint32_t compressed,raw,areas,crc;} Header;
typedef struct {Header h; const uint8_t *bounds,*input; uint8_t *pre;} Frame;
static Frame frames[150];
static int done[150], miss, mismatch;
static int64_t start,entry,stop;
static unsigned peak;
static uint8_t mode;
static void finish_refresh(void){
    lv_refr_now(NULL);
    while(lv_disp_get_default()->driver->draw_buf->flushing) taskYIELD();
}
static void wait_until(int64_t t){
    int64_t left;
    while((left=t-esp_timer_get_time())>0){
        if(left>12000)vTaskDelay(1); else esp_rom_delay_us(left>500?500:left);
    }
}
static void inflate_frame(Frame *f,uint8_t *dest,tinfl_decompressor *decoder){
    if(!f->h.raw)return;
    size_t in=f->h.compressed,out=f->h.raw;
    tinfl_init(decoder);
    tinfl_status s=tinfl_decompress(decoder,f->input,&in,dest,dest,&out,TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if(s!=TINFL_STATUS_DONE || out!=f->h.raw)abort();
}
static void boot_test(void){
    ESP_ERROR_CHECK(esp_flash_read(NULL,&mode,0xf00000,1));
    entry=esp_timer_get_time();
    unsigned before=esp_get_free_heap_size();
    heap_caps_monitor_local_minimum_free_size_start();
    size_t sum=0,max=0;
    const uint8_t *p=asset;
    for(int i=0;i<150;i++){
        Frame *f=frames+i;memcpy(&f->h,p,16); f->bounds=p+16;
        f->input=f->bounds+8*f->h.areas;p=f->input+f->h.compressed;
        sum+=f->h.raw; if(f->h.raw>max)max=f->h.raw;
    }
    uint8_t *buf=heap_caps_malloc((mode&1)?sum:max,MALLOC_CAP_SPIRAM);
    tinfl_decompressor *decoder=malloc(sizeof(*decoder));
    uint16_t *canvas=heap_caps_calloc(466*466,2,MALLOC_CAP_SPIRAM);
    if(!buf||!decoder||!canvas)abort();
    if((mode&1)){
        uint8_t *at=buf;
        for(int i=0;i<150;i++){frames[i].pre=at;inflate_frame(frames+i,at,decoder);at+=frames[i].h.raw;}
    }
    lv_img_dsc_t src={0};
    src.header.cf=LV_IMG_CF_TRUE_COLOR;src.header.w=src.header.h=466;
    src.data=(uint8_t*)canvas;src.data_size=466*466*2;
    lv_obj_t *image=lv_img_create(lv_scr_act());lv_img_set_src(image,&src);
    lv_obj_set_pos(image,0,0);finish_refresh();
    start=esp_timer_get_time();
    for(int i=0;i<150;i++){
        Frame *f=frames+i;
        if(!(mode&2))wait_until(start+(int64_t)i*1000000/60);
        uint8_t *at=(mode&1)?f->pre:buf;
        if(!(mode&1))inflate_frame(f,at,decoder);
        const uint8_t *end=at+f->h.raw;
        while(at<end){
            uint32_t token;memcpy(&token,at,4);at+=4;
            unsigned n=token&511,pos=token>>9;
            memcpy(canvas+pos,at,n*2);at+=n*2;
        }
        if((mode&2) && esp_crc32_le(0,(uint8_t*)canvas,src.data_size)!=f->h.crc)mismatch++;
        for(unsigned j=0;j<f->h.areas;j++){
            uint16_t a[4];memcpy(a,f->bounds+8*j,8);
            lv_area_t r={a[0],a[1],a[2],a[3]};lv_obj_invalidate_area(image,&r);
        }
        finish_refresh();done[i]=esp_timer_get_time()-start;
        if(done[i]>(int64_t)(i+1)*1000000/60)miss++;
    }
    if(!(mode&2))wait_until(start+2500000);
    stop=esp_timer_get_time();
    lv_obj_del(image);lv_img_cache_invalidate_src(&src);free(canvas);free(decoder);free(buf);
    peak=before-esp_get_minimum_free_heap_size();heap_caps_monitor_local_minimum_free_size_stop();
}
static void bench_report(void){
    printf("RESULT mode=%d misses=%d mismatch=%d setup=%lld sequence=%lld handoff=%lld boot=%lld peak=%u\n",mode,miss,mismatch,start-entry,stop-start,esp_timer_get_time()-stop,esp_timer_get_time(),peak);
    for(int i=0;i<150;i++)printf("FRAME %d %d\n",i,done[i]);
    printf("BENCH_DONE\n");fflush(stdout);
}
