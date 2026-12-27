#include <jni.h>
#include <pthread.h>
#include <android/bitmap.h>
#include <android/asset_manager_jni.h>
static AAssetManager *assets;
#include "gfx.h"
#include "engine.h"
#include "net.h"
/* Everything here runs on the single engine thread. */
static JNIEnv *env;
static jclass cls;
static jmethodID m_start,m_poll,m_cancel,m_glyph,m_download,m_external;
static uintptr_t stack_lo,stack_hi;
/* script coroutines run on their own stacks, where ART does not allow JNI calls */
static int on_thread_stack(void){char c;uintptr_t p=(uintptr_t)&c;return p>=stack_lo&&p<stack_hi;}
static jstring jstr_(const char *s){
    /* page data may hold bytes that are not valid (modified) UTF-8: go through byte[] */
    jsize n=(jsize)strlen(s);jbyteArray a=(*env)->NewByteArray(env,n);
    (*env)->SetByteArrayRegion(env,a,0,n,(const jbyte*)s);
    jclass sc=(*env)->FindClass(env,"java/lang/String");
    jmethodID init=(*env)->GetMethodID(env,sc,"<init>","([BLjava/lang/String;)V");
    jstring cs=(*env)->NewStringUTF(env,"UTF-8");
    jstring r=(*env)->NewObject(env,sc,init,a,cs);
    (*env)->DeleteLocalRef(env,a);(*env)->DeleteLocalRef(env,cs);(*env)->DeleteLocalRef(env,sc);
    return r;
}
static void copy_bytes(jbyteArray a,char *out,int cap){
    out[0]=0;if(!a)return;
    int n=(*env)->GetArrayLength(env,a);if(n>cap-1)n=cap-1;
    (*env)->GetByteArrayRegion(env,a,0,n,(jbyte*)out);out[n]=0;
}
int plat_net_start(const char *url,const u8 *raw,int rawn,int cap){
    if(!on_thread_stack())return 0;
    jstring u=jstr_(url);jbyteArray r=0;
    if(raw){r=(*env)->NewByteArray(env,rawn);(*env)->SetByteArrayRegion(env,r,0,rawn,(const jbyte*)raw);}
    int id=(*env)->CallStaticIntMethod(env,cls,m_start,u,r,cap);
    (*env)->DeleteLocalRef(env,u);if(r)(*env)->DeleteLocalRef(env,r);
    return id;
}
/* result: { int[]{status,truncated,cors}, ctype, location, error, body } */
int plat_net_poll(int id,NetResult *r,u8 *buf,int cap){
    memset(r,0,sizeof *r);
    if(!on_thread_stack())return 0;
    jobjectArray o=(*env)->CallStaticObjectMethod(env,cls,m_poll,id);
    if(!o)return 0;
    jintArray num=(*env)->GetObjectArrayElement(env,o,0);jint v[3];(*env)->GetIntArrayRegion(env,num,0,3,v);
    jbyteArray ct=(*env)->GetObjectArrayElement(env,o,1),loc=(*env)->GetObjectArrayElement(env,o,2),
        err=(*env)->GetObjectArrayElement(env,o,3),body=(*env)->GetObjectArrayElement(env,o,4);
    r->status=v[0];r->truncated=v[1];r->cors=v[2];
    copy_bytes(ct,r->ctype,sizeof r->ctype);copy_bytes(loc,r->location,sizeof r->location);copy_bytes(err,r->err,sizeof r->err);
    if(body){int n=(*env)->GetArrayLength(env,body);if(n>cap){n=cap;r->truncated=1;}(*env)->GetByteArrayRegion(env,body,0,n,(jbyte*)buf);r->len=n;}
    (*env)->DeleteLocalRef(env,num);(*env)->DeleteLocalRef(env,ct);(*env)->DeleteLocalRef(env,loc);
    (*env)->DeleteLocalRef(env,err);(*env)->DeleteLocalRef(env,body);(*env)->DeleteLocalRef(env,o);
    return r->err[0]?-1:1;
}
void plat_net_cancel(int id){if(on_thread_stack())(*env)->CallStaticVoidMethod(env,cls,m_cancel,id);}
/* native asset access: safe from any stack, including script coroutines */
u8 *plat_asset(const char *name,u32 *len){
    AAsset *a=assets?AAssetManager_open(assets,name,AASSET_MODE_STREAMING):0;
    if(!a)return 0;
    int n=(int)AAsset_getLength(a),got=0,r;u8 *p=n>0?mem_alloc_pages(((u32)n+4095)/4096):0;
    while(p&&got<n&&(r=AAsset_read(a,p+got,(size_t)(n-got)))>0)got+=r;
    AAsset_close(a);
    if(p)*len=(u32)got;
    return p;
}
int plat_glyph(u32 cp,int px,int serif,int bold,u8 *alpha,int box){
    if(!on_thread_stack())return 0;
    jbyteArray a=(*env)->CallStaticObjectMethod(env,cls,m_glyph,(jint)cp,px,serif,bold,box);
    if(!a)return 0;
    int ok=(*env)->GetArrayLength(env,a)==box*box;
    if(ok)(*env)->GetByteArrayRegion(env,a,0,box*box,(jbyte*)alpha);
    (*env)->DeleteLocalRef(env,a);return ok;
}
static void send_str(jmethodID m,const char *a,const char *b){
    if(!on_thread_stack())return;
    jstring x=jstr_(a),y=b?jstr_(b):0;
    if(b)(*env)->CallStaticVoidMethod(env,cls,m,x,y);else (*env)->CallStaticVoidMethod(env,cls,m,x);
    (*env)->DeleteLocalRef(env,x);if(y)(*env)->DeleteLocalRef(env,y);
}
void plat_download(const char *url,const char *ctype){send_str(m_download,url,ctype);}
void plat_external(const char *url){send_str(m_external,url,0);}

#define J(r,name) JNIEXPORT r JNICALL Java_com_nagisinnra_browser_Engine_##name
J(void,init)(JNIEnv *e,jclass c,jobject am){
    env=e;assets=AAssetManager_fromJava(e,(*e)->NewGlobalRef(e,am));cls=(*e)->NewGlobalRef(e,c);
    pthread_attr_t at;void *base;size_t size;
    pthread_getattr_np(pthread_self(),&at);pthread_attr_getstack(&at,&base,&size);pthread_attr_destroy(&at);
    stack_lo=(uintptr_t)base;stack_hi=stack_lo+size;
    m_start=(*e)->GetStaticMethodID(e,c,"netStart","(Ljava/lang/String;[BI)I");
    m_poll=(*e)->GetStaticMethodID(e,c,"netPoll","(I)[Ljava/lang/Object;");
    m_cancel=(*e)->GetStaticMethodID(e,c,"netCancel","(I)V");
    m_glyph=(*e)->GetStaticMethodID(e,c,"glyph","(IIIII)[B");
    m_download=(*e)->GetStaticMethodID(e,c,"download","(Ljava/lang/String;Ljava/lang/String;)V");
    m_external=(*e)->GetStaticMethodID(e,c,"external","(Ljava/lang/String;)V");
    eng_init();
}
J(void,viewport)(JNIEnv *e,jclass c,jint w,jint h,jint sc){env=e;eng_viewport(w,h,sc);}
J(jint,tick)(JNIEnv *e,jclass c){env=e;int d=eng_tick()!=0;return d|(eng_busy()?2:0);}
J(void,render)(JNIEnv *e,jclass c,jobject bmp){
    env=e;AndroidBitmapInfo in;void *px;
    if(AndroidBitmap_getInfo(e,bmp,&in)||in.format!=ANDROID_BITMAP_FORMAT_RGB_565)return;
    if((int)in.width!=SW||(int)in.height!=SH)return;
    /* draw off screen first: fonts may call back into Java, which is not allowed while pixels are locked */
    static u16 *back;static size_t cap;size_t need=(size_t)SW*SH;
    if(need>cap){free(back);back=malloc(need*2);cap=back?need:0;}
    if(!back)return;
    eng_render(back);
    if(AndroidBitmap_lockPixels(e,bmp,&px))return;
    for(int y=0;y<SH;y++)memcpy((u8*)px+(size_t)y*in.stride,back+(size_t)y*SW,(size_t)SW*2);
    AndroidBitmap_unlockPixels(e,bmp);
}
static jbyteArray bytes(JNIEnv *e,const char *s){
    jsize n=(jsize)strlen(s);jbyteArray a=(*e)->NewByteArray(e,n);
    (*e)->SetByteArrayRegion(e,a,0,n,(const jbyte*)s);return a;
}
J(jbyteArray,cmd)(JNIEnv *e,jclass c,jint op,jint a,jint b,jbyteArray s){
    env=e;char in[2048],out[2048];copy_bytes(s,in,sizeof in);
    eng_cmd(op,a,b,in,out,sizeof out);return bytes(e,out);
}
J(jbyteArray,state)(JNIEnv *e,jclass c){env=e;static char out[24000];eng_state(out,sizeof out);return bytes(e,out);}
