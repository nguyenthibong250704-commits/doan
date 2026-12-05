#include "rfid.hpp"
#include "pins.hpp"
#include "sdcard.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>

static const char *TAG = "rfid";
static spi_device_handle_t g_dev = nullptr;
static std::mutex g_mu;
static std::map<std::string,std::string> g_cards; // name -> UID
static std::string g_arm_name, g_arm_uid, g_arm_error;
static bool g_arm_active=false, g_arm_done=false;
static std::string g_face_name, g_card_uid;
static int64_t g_face_at=0, g_card_at=0, g_last_accept=0;
static rfid_result_cb_t g_cb;
static constexpr int64_t WINDOW_US = 10LL*1000000;

static bool xfer(uint8_t a, uint8_t d, uint8_t *rx=nullptr) {
    spi_transaction_t t={}; uint8_t tx[2]={a,d}, r[2]={};
    t.length=16; t.tx_buffer=tx; t.rx_buffer=r;
    if (spi_device_transmit(g_dev,&t)!=ESP_OK) return false;
    if(rx) *rx=r[1]; return true;
}
static bool wr(uint8_t reg,uint8_t v){ return xfer((reg<<1)&0x7e,v); }
static uint8_t rd(uint8_t reg){uint8_t v=0; xfer(((reg<<1)&0x7e)|0x80,0,&v); return v;}
static void setb(uint8_t reg,uint8_t mask){wr(reg,rd(reg)|mask);}
static void clearb(uint8_t reg,uint8_t mask){wr(reg,rd(reg)&~mask);}
static void antenna(bool on){ if(on){uint8_t v=rd(0x14); if(!(v&3))setb(0x14,3);}else clearb(0x14,3); }
static void reset_chip(){wr(0x01,0x0f); vTaskDelay(pdMS_TO_TICKS(50)); wr(0x2a,0x8d); wr(0x2b,0x3e); wr(0x2d,30); wr(0x2c,0); wr(0x15,0x40); wr(0x11,0x3d); antenna(true);}
static bool transceive(const uint8_t *data,size_t len,uint8_t *out,size_t &outlen){
    wr(0x01,0x00); wr(0x0a,0x80); for(size_t i=0;i<len;i++)wr(0x09,data[i]);
    wr(0x01,0x0c); setb(0x0d,0x80);
    for(int i=0;i<40;i++){uint8_t irq=rd(0x04); if(irq&0x30)break; if(irq&0x01)return false; vTaskDelay(pdMS_TO_TICKS(2));}
    if(rd(0x06)&0x1b)return false;
    size_t n=rd(0x0a)&0x7f; if(n>outlen)n=outlen;
    for(size_t i=0;i<n;i++)out[i]=rd(0x09); outlen=n; return n>0;
}
static bool read_uid(std::string &uid){
    uint8_t req=0x26, ans[8]; size_t n=sizeof(ans); wr(0x0d,0x07);
    if(!transceive(&req,1,ans,n)||n<2)return false;
    const uint8_t anti[2]={0x93,0x20}; n=sizeof(ans); wr(0x0d,0x00);
    if(!transceive(anti,2,ans,n)||n<5)return false;
    if((uint8_t)(ans[0]^ans[1]^ans[2]^ans[3])!=ans[4])return false;
    char b[12]; snprintf(b,sizeof(b),"%02X:%02X:%02X:%02X",ans[0],ans[1],ans[2],ans[3]); uid=b;
    return true;
}
static bool load_db(){
    g_cards.clear(); FILE*f=fopen("/sdcard/rfid.csv","r"); if(!f)return true;
    char line[128],name[64],uid[32]; while(fgets(line,sizeof(line),f)){if(sscanf(line,"%63[^,],%31s",name,uid)==2)g_cards[name]=uid;} fclose(f); return true;
}
static bool save_db(){
    if(!sd_ok())return false; FILE*f=fopen("/sdcard/rfid.csv.tmp","w"); if(!f)return false;
    for(auto &e:g_cards)fprintf(f,"%s,%s\n",e.first.c_str(),e.second.c_str());
    bool ok=fflush(f)==0; fclose(f); if(!ok)return false; remove("/sdcard/rfid.csv"); return rename("/sdcard/rfid.csv.tmp","/sdcard/rfid.csv")==0;
}
static std::string name_for_uid(const std::string&u){for(auto&e:g_cards)if(e.second==u)return e.first;return {};}
static void process_uid(const std::string &uid){
    rfid_result_cb_t cb; bool call=false,ok=false; std::string name,reason;
    {
      std::lock_guard<std::mutex>lk(g_mu);
      if(g_arm_active){
        for(auto&e:g_cards)if(e.second==uid&&e.first!=g_arm_name){g_arm_error="The da duoc gan cho nguoi khac";g_arm_active=false;g_arm_done=true;return;}
        g_cards[g_arm_name]=uid;
        if(!save_db()){g_arm_error="Khong ghi duoc /sdcard/rfid.csv";g_arm_active=false;g_arm_done=true;return;}
        g_arm_uid=uid;g_arm_done=true;g_arm_active=false;ESP_LOGI(TAG,"RFID bound %s -> %s",g_arm_name.c_str(),uid.c_str());return;
      }
      g_card_uid=uid; g_card_at=esp_timer_get_time();
      std::string card_name=name_for_uid(uid);
      if(card_name.empty()){call=true;reason="THE_CHUA_DANG_KY";}
      else if(!g_face_name.empty() && g_face_name==card_name && g_face_at>0 && g_card_at-g_face_at<=WINDOW_US){
        if(g_card_at-g_last_accept>5000000){call=true;ok=true;name=card_name;g_last_accept=g_card_at;}
        g_face_name.clear();g_face_at=0;g_card_uid.clear();g_card_at=0;
      } else if(!g_face_name.empty() && g_face_at>0 && g_card_at-g_face_at<=WINDOW_US){call=true;reason="KHUON_MAT_VA_THE_KHONG_KHOP";g_face_name.clear();g_face_at=0;}
      cb=g_cb;
    }
    if(call&&cb)cb(ok,name,uid,reason);
}
static void reader_task(void*){std::string last;int64_t last_at=0;for(;;){std::string u;if(read_uid(u)){int64_t now=esp_timer_get_time();if(u!=last){process_uid(u);last=u;last_at=now;}vTaskDelay(pdMS_TO_TICKS(500));}else{last.clear();vTaskDelay(pdMS_TO_TICKS(50));}}}

bool rfid_init(){
    if(!sd_ok()){ESP_LOGE(TAG,"SD card required to persist RFID associations");return false;}
    spi_device_interface_config_t dev={}; dev.clock_speed_hz=1000000;dev.mode=0;dev.spics_io_num=pins::RFID_CS;dev.queue_size=1;
    esp_err_t e=spi_bus_add_device(SPI2_HOST,&dev,&g_dev);if(e!=ESP_OK){ESP_LOGE(TAG,"spi_bus_add_device: %s",esp_err_to_name(e));return false;}
    gpio_config_t c={};c.pin_bit_mask=1ULL<<pins::RFID_CS;c.mode=GPIO_MODE_OUTPUT;gpio_config(&c);gpio_set_level((gpio_num_t)pins::RFID_CS,1);
    load_db(); reset_chip();
    uint8_t v=rd(0x37);if(v==0x00||v==0xff){ESP_LOGE(TAG,"MFRC522 not responding (VersionReg=0x%02X)",v);return false;}
    xTaskCreate(reader_task,"rfid_reader",4096,nullptr,4,nullptr);ESP_LOGI(TAG,"MFRC522 ready, VersionReg=0x%02X",v);return true;
}
void rfid_set_result_cb(rfid_result_cb_t cb){std::lock_guard<std::mutex>lk(g_mu);g_cb=cb;}
void rfid_face_seen(const std::string&name,int){std::lock_guard<std::mutex>lk(g_mu);g_face_name=name;g_face_at=esp_timer_get_time();if(!g_card_uid.empty()&&g_card_at>0&&g_face_at-g_card_at<=WINDOW_US){std::string cn=name_for_uid(g_card_uid);auto cb=g_cb;auto uid=g_card_uid;bool ok=(cn==name&&!cn.empty());g_face_name.clear();g_face_at=0;g_card_uid.clear();g_card_at=0;if(cb){ // invoke outside lock via tiny detached FreeRTOS task is unnecessary; callback is non-blocking queue/log only
      cb(ok,ok?name:"",uid,ok?"":"KHUON_MAT_VA_THE_KHONG_KHOP");}}
}
bool rfid_arm(const std::string&name){std::lock_guard<std::mutex>lk(g_mu);if(!sd_ok()||name.empty())return false;g_arm_name=name;g_arm_uid.clear();g_arm_error.clear();g_arm_done=false;g_arm_active=true;return true;}
void rfid_cancel_arm(){std::lock_guard<std::mutex>lk(g_mu);g_arm_active=false;g_arm_done=false;}
bool rfid_arm_status(bool&done,std::string&name,std::string&uid,std::string&error){std::lock_guard<std::mutex>lk(g_mu);done=g_arm_done;name=g_arm_name;uid=g_arm_uid;error=g_arm_error;return g_arm_active||g_arm_done;}
std::string rfid_uid_for(const std::string&name){std::lock_guard<std::mutex>lk(g_mu);auto i=g_cards.find(name);return i==g_cards.end()?"":i->second;}
void rfid_unbind_person(const std::string&name){std::lock_guard<std::mutex>lk(g_mu);g_cards.erase(name);save_db();}
void rfid_clear_all(){std::lock_guard<std::mutex>lk(g_mu);g_cards.clear();save_db();}
