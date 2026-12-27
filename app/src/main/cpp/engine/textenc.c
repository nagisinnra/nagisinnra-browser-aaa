/* Character set detection and conversion. */
#include "textenc.h"
#include "gfx.h"
extern const unsigned short sjis_uni[60][189];
u32 sjis_cp(int lead,int trail){
    int r=(lead>=0x81&&lead<=0x9F)?lead-0x81:(lead>=0xE0&&lead<=0xFC)?lead-0xE0+31:-1;
    if(r<0||trail<0x40||trail>0xFC)return 0;
    return sjis_uni[r][trail-0x40];
}
/* number of bad sequences in the first part of the text for one encoding */
static int errors(const u8 *s,int n,int cs){
    int bad=0;
    for(int i=0;i<n&&bad<8;){
        u8 b=s[i];
        if(b<0x80){i++;continue;}
        if(cs==CS_UTF8){
            int need=(b>=0xC2&&b<0xE0)?1:(b&0xF0)==0xE0?2:(b>=0xF0&&b<0xF5)?3:-1,k=1;
            if(need<0){bad++;i++;continue;}
            while(k<=need&&i+k<n&&(s[i+k]&0xC0)==0x80)k++;
            if(k<=need&&i+k<n)bad++;                  /* a sequence cut by the end of the sample is fine */
            i+=k;
        } else if(cs==CS_SJIS){
            if(b>=0xA1&&b<=0xDF){i++;continue;}
            if(i+1>=n)break;
            if(!sjis_cp(b,s[i+1])){bad++;i++;}else i+=2;
        } else {                                      /* EUC-JP */
            if(i+1>=n)break;
            if(b==0x8E&&s[i+1]>=0xA1&&s[i+1]<=0xDF){i+=2;continue;}
            if(b==0x8F&&i+2<n){i+=3;continue;}
            if(b>=0xA1&&b<=0xFE&&s[i+1]>=0xA1&&s[i+1]<=0xFE)i+=2;else{bad++;i++;}
        }
    }
    return bad;
}
int text_guess(const u8 *s,int n){
    if(n>16000)n=16000;
    if(!errors(s,n,CS_UTF8))return CS_UTF8;
    int sj=errors(s,n,CS_SJIS),eu=errors(s,n,CS_EUC);
    /* Japanese text has many high-byte pairs; Western Latin-1 has isolated high bytes */
    int high=0,pairs=0;
    for(int i=0;i<n;i++)if(s[i]>=0x80){high++;if(i+1<n&&(s[i+1]>=0x80||(i&&s[i-1]>=0x80)||s[i]<0xA0))pairs++;}
    if(pairs*3<high)return CS_LATIN1;
    if(!eu)return CS_EUC;
    if(sj<=eu&&sj<4)return CS_SJIS;
    if(eu<4)return CS_EUC;
    return CS_LATIN1;
}
int text_to_utf8(const u8 *s,int n,char *dst,int cap){
    int o=0,i=0,cs,u16=0;
    if(n>=3&&s[0]==0xEF&&s[1]==0xBB&&s[2]==0xBF){i=3;cs=CS_UTF8;}
    else if(n>=2&&s[0]==0xFF&&s[1]==0xFE){i=2;u16=1;cs=0;}
    else if(n>=2&&s[0]==0xFE&&s[1]==0xFF){i=2;u16=2;cs=0;}
    else cs=text_guess(s,n);
    if(!u16&&cs==CS_UTF8){                            /* copy, keeping whole characters */
        int l=n-i;if(l>cap-1){l=cap-1;while(l>0&&(s[i+l]&0xC0)==0x80)l--;}
        memcpy(dst,s+i,(u32)l);dst[l]=0;return l;
    }
    while(i<n&&o<cap-4){
        u32 c;
        if(u16){
            if(i+1>=n)break;
            c=u16==1?(u32)s[i]|((u32)s[i+1]<<8):((u32)s[i]<<8)|s[i+1];i+=2;
            if(c>=0xD800&&c<0xE000){if(c<0xDC00)i+=2;c=0x3013;}
        } else c=html_decode_char(s,n,&i,cs);
        o+=utf8_encode(c,dst+o);
    }
    dst[o]=0;return o;
}
