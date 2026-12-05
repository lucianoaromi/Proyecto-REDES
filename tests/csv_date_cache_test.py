"""CSV real y rutas /csv, /clearcsv con SPIFFS simulado, sin hardware ni red."""
import argparse
from pathlib import Path
import re
import subprocess
parser=argparse.ArgumentParser()
parser.add_argument('--compiler', required=True)
parser.add_argument('--output', type=Path, required=True)
args=parser.parse_args()
root=Path(__file__).resolve().parents[1]
source=(root/'ESP8266_DHT22/ESP8266_DHT22.ino').read_text(encoding='utf-8')
def function(name):
    m=re.search(r'^(?:String|void|bool) '+name+r'\([^\n]*\) \{',source,re.M)
    assert m,name
    return source[m.start():source.index('\n}',m.start())+2]
def route(name,next_name):
    if name == 'clearcsv':
        return source.split('  if (clearStatus != 0) {\n',1)[1].split('\n  // /csvinfo',1)[0].rsplit('\n  }',1)[0]
    target = f"GET /{name} "
    return source.split(f'  if (strncmp(requestLine, "{target}", {len(target)}) == 0) {{\n',1)[1].split(f'\n  // /{next_name}',1)[0].rsplit('\n  }',1)[0]
prefix=r'''
#define PSTR(s) s
#define printf_P printf
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
void yield();
#include "csv_weather_format.h"
#include "csv_spiffs.h"
uint32_t ticks=0;
uint32_t millis(){return ticks;}
void delay(unsigned ms){ticks+=ms;}
#include "csv_clear_auth.h"
using __FlashStringHelper=char;
#define F(s) s
#define PERF_CSV_BEGIN(...) ((void)0)
#define PERF_HTTP_ROUTE(...) ((void)0)
#define PERF_HTTP_PHASE(...) ((void)0)
struct String: std::string {
  using std::string::string;
  String(const std::string &s):std::string(s){}
  String substring(size_t a,size_t b) const{return substr(a,b-a);}
  void toCharArray(char *out,size_t count)const{size_t n=std::min(size(),count-1);memcpy(out,data(),n);out[n]=0;}
};
void yield(){}
#include "http_request_reader.h"
struct {
  std::string log;
  void println(const char *text){log+=text;log+='\n';}
  template<class... T>void printf(const char *format,T... values){
    char buffer[256];snprintf(buffer,sizeof(buffer),format,values...);log+=buffer;
  }
} Serial;
struct FSInfo { size_t totalBytes, usedBytes, blockSize; };
enum SeekMode { SeekEnd, SeekSet };
enum class RowFault { None, LostOnFlush, ExtraByte, ChangedDigit, MissingLF, ChangedCR, Reopen, Seek, Read };
struct FakeFs {
  std::map<std::string,std::string> files;
  std::string denyOpen, denyWrite, denyRead, denyRenameFrom, denyRenameTo, denyRemove;
  std::string failStat, failFstat, falseExists, falseMissing, installedTail;
  bool infoOk=true, full=false, shortWrite=false, rowClosed=false;
  size_t total=2000000,used=100000,block=4096;
  RowFault rowFault=RowFault::None;
  size_t renames=0, verifiedBytes=0, firstVerifiedOffset=0;
  std::string faultPath;
  unsigned faultPass=0;
  size_t faultOffset=0;
  size_t reads=0,writes=0;
  mutable size_t operations=0;
  bool exists(const char *path)const{++operations;return falseExists!=path && files.count(path)!=0;}
  bool remove(const char *path){if(denyRemove==path)return false;return files.erase(path)!=0;}
  bool rename(const char *a,const char *b){
    ++renames;
    if(denyRenameFrom==a || denyRenameTo==b || !files.count(a) || files.count(b))return false;
    files[b]=files.at(a);files.erase(a);
    if(std::string(a)=="/historial_clima.tmp")files[b]+=installedTail;
    return true;
  }
  bool info(FSInfo &out){out={total,full?total:used,block};return infoOk;}
  struct File {
    FakeFs *fs=nullptr; std::string path; size_t pos=0; char mode='r'; bool ok=false;
    size_t rowStart=0;
    unsigned pass=0;
    bool verifyingAppend=false;
    explicit operator bool()const{return ok;}
    size_t size()const{return ok && fs->failFstat!=path?fs->files.at(path).size():0;}
    const char *name()const{return ok && fs->failFstat!=path?path.c_str():"";}
    size_t position()const{return pos;}
    bool seek(size_t offset,SeekMode origin){
      if(!ok || offset>fs->files.at(path).size())return false;
      if(origin==SeekSet && fs->rowFault==RowFault::Seek)return false;
      if(origin==SeekSet && offset==0)++pass;
      verifyingAppend=origin==SeekSet && offset>0;
      pos=origin==SeekEnd ? fs->files.at(path).size()-offset : offset;
      return true;
    }
    bool available()const{return ok && pos<size();}
    int read(){if(!ok || pos>=fs->files.at(path).size() || fs->denyRead==path)return -1;++fs->reads;return static_cast<unsigned char>(fs->files.at(path)[pos++]);}
    int read(uint8_t *out,size_t count){
      if(!ok || mode!='r' || fs->denyRead==path)return 0;
      size_t n=std::min(count,size()-pos);
      if(verifyingAppend){
        if(!fs->rowClosed)return 0;
        if(fs->verifiedBytes==0)fs->firstVerifiedOffset=pos;
        if(fs->rowFault==RowFault::Read)n/=2;
        fs->verifiedBytes+=n;
      }
      if(path==fs->faultPath && pass==fs->faultPass && fs->faultOffset<pos+n)
        n=fs->faultOffset>pos ? fs->faultOffset-pos : 0;
      memcpy(out,fs->files.at(path).data()+pos,n);
      pos+=n;fs->reads+=n;
      return static_cast<int>(n);
    }
    size_t write(const uint8_t *data,size_t n){
      ++fs->writes;
      if(!ok || mode=='r' || fs->denyWrite==path)return 0;
      size_t length=fs->shortWrite?std::min(n,size_t(10)):n;
      if(mode=='a')pos=fs->files[path].size();
      if(pos>0 && pos==fs->files[path].size()){rowStart=pos;fs->rowClosed=false;}
      fs->files[path].replace(pos,length,reinterpret_cast<const char*>(data),length);
      pos+=length;
      return length;
    }
    size_t println(const char *s){std::string text=std::string(s)+"\r\n";return write(reinterpret_cast<const uint8_t*>(text.data()),text.size());}
    // El wrapper SPIFFS no traslada los errores internos de flush/close a Print.
    int getWriteError()const{return 0;}
    void flush(){
      if(rowStart && fs->rowFault==RowFault::LostOnFlush)fs->files.at(path).resize(rowStart);
    }
    void close(){
      if(ok && rowStart){
        auto &bytes=fs->files.at(path);
        switch(fs->rowFault){
          case RowFault::ExtraByte: bytes.push_back('!');break;
          case RowFault::ChangedDigit: bytes[rowStart]='2';break;
          case RowFault::MissingLF: bytes.pop_back();break;
          case RowFault::ChangedCR: bytes[bytes.size()-2]=' ';break;
          default: break;
        }
        fs->rowClosed=true;
      }
      ok=false;
    }
  };
  File open(const char *path,const char *mode){
    ++operations;
    if(denyOpen==path || (mode[0]=='r' && !files.count(path)))return {};
    if(std::string(mode)=="r" && rowClosed && rowFault==RowFault::Reopen)return {};
    if(mode[0]=='w')files[path].clear();
    if(mode[0]=='a')files.try_emplace(path);
    return {this,path,0,mode[1]=='+' ? '+' : mode[0],true,0};
  }
} SPIFFS;
namespace CsvSpiffs {
Entry inspect(const char *path){
  ++SPIFFS.operations;
  if(SPIFFS.failStat==path)return {State::Error,0};
  const auto file=SPIFFS.files.find(path);
  if(file==SPIFFS.files.end() || SPIFFS.falseMissing==path)return {State::Missing,0};
  return {State::Present,file->second.size()};
}
bool createExclusive(const char *path){
  ++SPIFFS.operations;
  return SPIFFS.denyOpen!=path && SPIFFS.files.emplace(path,"").second;
}
}
using File=FakeFs::File;
struct Client {
  std::string response;size_t maxWrite=512;bool fail=false;int stops=0;
  std::string incoming="Authorization: Bearer fixture-clear-password\r\n\r\n";
  size_t position=0;uint32_t nextByte=0,byteDelay=0;bool keepOpen=true;
  bool available()const{return position<incoming.size() && int32_t(ticks-nextByte)>=0;}
  bool connected()const{return keepOpen || position<incoming.size();}
  int read(){if(!available())return -1;nextByte=ticks+byteDelay;return static_cast<unsigned char>(incoming[position++]);}
  size_t write(const uint8_t *data,size_t n){if(fail)return 0;n=std::min(n,maxWrite);response.append(reinterpret_cast<const char*>(data),n);return n;}
  void print(const std::string &s){response+=s;}
  void println(const std::string &s=""){print(s+"\r\n");}
  void println(size_t n){println(std::to_string(n));}
  void stop(){++stops;}
  void stop(unsigned){stop();}
  void setTimeout(unsigned){}
};
const char* LOG_FILE="/historial_clima.csv";
const char* LEGACY_LOG_FILE="/historial.csv";
const char* LOG_TEMP_FILE="/historial_clima.tmp";
const char* LOG_BACKUP_FILE="/historial_clima.bak";
const unsigned long MAX_LOG_LINES=8640;
bool spiffsOk=true,csvReady=false,csvReadable=false;
unsigned long logLines=0;
char primeraFechaCSV[11]="",ultimaFechaCSV[11]="",primeraFechaLegacy[11]="",ultimaFechaLegacy[11]="";
float tempApi=NAN,humApi=NAN;
time_t weatherLastSuccessTime=0;
int checks=0;
void check(bool ok,const char *label){++checks;if(!ok){std::cerr<<"FAIL: "<<label<<'\n';std::exit(1);}}
'''
suffix=r'''
void reset(){SPIFFS=FakeFs{};spiffsOk=true;csvReady=false;csvReadable=false;csvStorageState=WeatherCsv::StorageState::Unconfirmed;Serial.log.clear();tempApi=humApi=NAN;weatherLastSuccessTime=0;ticks=0;}
std::string header(){return std::string(WeatherCsv::HEADER)+"\r\n";}
void verifyStorageDiagnostics(){
 const String date="18/11/2026 12:05:00";
 const std::string row=date+",26.0,51,,,\r\n";
 auto begin=[](){reset();iniciarLog();SPIFFS.block=8192;Serial.log.clear();};
 auto add=[&](){agregarRegistroLog(date,26,51);};
 auto resumed=[](){return Serial.log.find("Registro reanudado")!=std::string::npos;};
 begin();add();
 check(Serial.log.find("Registro normal; fila confirmada")!=std::string::npos && logLines==1,"normal solo tras confirmar fila");
 auto log=Serial.log;add();check(Serial.log==log && logLines==2,"normal no repite mensajes");
 SPIFFS.used=SPIFFS.total-8223;add();
 check(Serial.log.find("disponible=8223 B; requerido=8224 B")!=std::string::npos &&
       csvReady && logLines==2,"margen exacto de fila mas bloque, sin deshabilitar");
 log=Serial.log;auto files=SPIFFS.files;
 for(int i=0;i<3;++i)add();
 check(Serial.log==log && SPIFFS.files==files && !resumed(),"escasez repetida no genera mensajes ni escrituras");
 SPIFFS.used=SPIFFS.total-8224;add();
 check(resumed() && csvReady && logLines==3 && SPIFFS.files.at(LOG_FILE)==files.at(LOG_FILE)+row,"reanuda en limite exacto despues de verificar");
 log=Serial.log;add();check(Serial.log==log,"recuperacion se informa una vez");
 SPIFFS.infoOk=false;add();
 check(Serial.log.find("Error al consultar SPIFFS")!=std::string::npos,"info fallida diferenciada");
 log=Serial.log;files=SPIFFS.files;add();
 check(Serial.log==log && SPIFFS.files==files,"error info repetido sin diagnostico extra");
 SPIFFS.infoOk=true;SPIFFS.used=SPIFFS.total+1;add();
 check(Serial.log==log && SPIFFS.files==files,"info incoherente permanece en error");
 SPIFFS.used=100000;SPIFFS.denyOpen=LOG_FILE;add();
 check(Serial.log.find("Registro reanudado",log.size())==std::string::npos && csvReady,"info recuperada sin apertura no anuncia recuperacion");
 SPIFFS.denyOpen.clear();add();
 check(Serial.log.find("Registro reanudado",log.size())!=std::string::npos,"info recuperada y fila verificada reanudan");
 for(const auto fault:{RowFault::LostOnFlush,RowFault::Read}){
   begin();SPIFFS.full=true;add();Serial.log.clear();
   SPIFFS.full=false;SPIFFS.rowFault=fault;add();
   check(!csvReady && !resumed(),"fallo tras recuperar espacio conserva suspension");
   log=Serial.log;files=SPIFFS.files;SPIFFS.rowFault=RowFault::None;add();
   check(!csvReady && Serial.log==log && SPIFFS.files==files,"sin reactivacion por diagnostico ni falso aviso");
 }
 begin();SPIFFS.full=true;add();Serial.log.clear();SPIFFS.full=false;
 SPIFFS.files[LOG_BACKUP_FILE]=header();files=SPIFFS.files;iniciarLog();add();
 check(!csvReady && !resumed() && SPIFFS.files==files,"activo y bak ambiguos conservan prioridad");
 begin();SPIFFS.infoOk=false;add();Serial.log.clear();SPIFFS.infoOk=true;SPIFFS.full=true;add();
 check(Serial.log.find("Espacio insuficiente")!=std::string::npos && !resumed(),"info recuperada pero aun sin espacio");
 begin();SPIFFS.full=true;add();Serial.log.clear();SPIFFS.full=false;logLines=MAX_LOG_LINES-1;
 SPIFFS.denyWrite=LOG_TEMP_FILE;add();
 check(!csvReady && !resumed(),"rotacion fallida no anuncia registro reanudado");
}
void verifyCsvDownloads(){
 const std::string oldHeader="FechaHora,Temperatura,Hum.edad\r\n";
 const std::string oldRow="01/11/2026 12:00:00,20.0,48";
 const std::string activeRow="02/11/2026 12:00:00,24.0,50,,,";
 const std::string weatherRow="03/11/2026 12:00:00,24.0,50,25.0,62,03/11/2026 11:45:00";
 const std::string good=header()+activeRow+"\r\n"+weatherRow+"\r\n";
 const std::string combined=header()+oldRow+",,,\r\n"+activeRow+"\r\n"+weatherRow+"\r\n";
 auto body=[](const Client &c){return c.response.substr(c.response.find("\r\n\r\n")+4);};
 auto advertised=[](const Client &c){
   const auto start=c.response.find("Content-Length: ");
   check(start!=std::string::npos,"longitud anunciada");
   return static_cast<size_t>(std::stoul(c.response.substr(start+16)));
 };
 auto download=[&](const std::string &expected,bool partial){
   Client client;client.maxWrite=13;csvDownload(client);
   check(client.response.find("HTTP/1.1 200 OK\r\n")==0 && client.stops==1,"exportacion preparada antes del exito");
   check((client.response.find("X-CSV-Estado: parcial\r\n")!=std::string::npos)==partial &&
         (client.response.find("filename=\"parcial_")!=std::string::npos)==partial,"nombre y cabecera distinguen descarga parcial");
   check(body(client)==expected && advertised(client)==expected.size(),"CSV y longitud exactos, sin fila repetida ni incompleta");
 };
 auto refused=[](){
   Client c;csvDownload(c);
   check(c.response.find("HTTP/1.1 500")==0 && c.response.find("text/csv")==std::string::npos &&
         c.response.find("200 OK")==std::string::npos && c.stops==1,"falla antes de ofrecer un archivo");
 };
 auto fixture=[&](const std::string &active){
   reset();SPIFFS.files[LEGACY_LOG_FILE]=oldHeader+oldRow+"\n";SPIFFS.files[LOG_FILE]=active;
 };
 fixture(good);iniciarLog();download(combined,false);
 for(const std::string &tail:std::initializer_list<std::string>{
       "04/11/2026 12:", weatherRow, weatherRow+"\r", "04/11/2026 12:00:00,22.0",
       "04/11/2026 12:00:00,22.0\r\n", "04/11/2026 12:00:00,22.0,51,23.0,44,"}){
   fixture(good+tail);
   const auto original=SPIFFS.files;
   for(int boot=0;boot<2;++boot){
     iniciarLog();
     check(!csvReady && csvReadable && logLines==2 && std::string(primeraFechaCSV)=="01/11/2026" &&
           std::string(ultimaFechaCSV)=="03/11/2026","cache y contador solo del prefijo validado");
     agregarRegistroLog("05/11/2026 12:00:00",30,60);download(combined,true);
     check(SPIFFS.files==original && SPIFFS.writes==0 && SPIFFS.renames==0,"dos reinicios y descarga totalmente de solo lectura");
   }
 }
 std::string bulk=header();
 for(int i=0;i<5292;++i)bulk+=activeRow+"\r\n";
 reset();SPIFFS.files[LOG_FILE]=bulk+"17/11/";const auto saved=SPIFFS.files;
 iniciarLog();download(bulk,true);check(logLines==5292 && SPIFFS.files==saved,"5292 filas recuperadas byte a byte");

 for(const auto &bad:{std::string("cabecera incorrecta\r\n")+weatherRow+"\r\n",
                      good+"texto arbitrario",good+"01/11/2026 12:00:00,22.0\r\n"+weatherRow+"\r\n",
                      good+"99/99/2026 12:00:00,24.0,50,,,\r\n",good+"31/04/2026",
                      good+"29/02/2025",good+std::string(200,'1'),
                      good+std::string("02/11/2026\0resto",16),good+"04/11/2026 12:00:00,x,50,,,\r\n"}){
   fixture(bad);auto original=SPIFFS.files;iniciarLog();refused();
   check(!csvReady && !csvReadable && SPIFFS.files==original,"corrupcion o cabecera invalida no habilitan recuperacion");
 }
 reset();SPIFFS.files[LOG_FILE]=header()+"17/";iniciarLog();refused();
 reset();SPIFFS.files[LEGACY_LOG_FILE]=oldHeader+oldRow+"\r\n"+"05/11/";auto original=SPIFFS.files;
 iniciarLog();download(header()+oldRow+",,,\r\n",true);
 check(SPIFFS.files==original && !csvReady && logLines==0,"legado recuperado sin crear archivo activo");
 SPIFFS.files[LOG_FILE]=good;original=SPIFFS.files;iniciarLog();refused();
 check(SPIFFS.files==original,"un hueco entre el legado y el activo no es una cola final");
 fixture(good+"04/11/");SPIFFS.files[LOG_BACKUP_FILE]=good;original=SPIFFS.files;
 iniciarLog();refused();check(SPIFFS.files==original,"respaldo ambiguo intacto");
 fixture(good+"04/11/");SPIFFS.files[LOG_TEMP_FILE]=header();original=SPIFFS.files;
 iniciarLog();refused();check(SPIFFS.files==original,"temporal de rotacion conservado");
 reset();SPIFFS.files[LOG_FILE]="";iniciarLog();download(header(),false);

 fixture(good);iniciarLog();SPIFFS.files[LOG_FILE].append("04/11/");
 download(combined,true);check(!csvReady,"deteccion de cola durante descarga suspende escritura");
 fixture(bulk+"17/");original=SPIFFS.files;
 SPIFFS.faultPath=LOG_FILE;SPIFFS.faultPass=1;SPIFFS.faultOffset=bulk.size()+1;
 iniciarLog();refused();check(!csvReady && !csvReadable && SPIFFS.files==original,"lectura corta en el ultimo bloque no es EOF");
 SPIFFS.faultPass=0;iniciarLog();SPIFFS.faultPass=1;SPIFFS.faultOffset=600;
 refused();check(SPIFFS.files==original,"error previo a anunciar el archivo");
 SPIFFS.faultPass=2;SPIFFS.faultOffset=1536;
 Client late;csvDownload(late);
 check(late.response.find("HTTP/1.1 200 OK")==0 && !body(late).empty() && body(late).size()<advertised(late) &&
       SPIFFS.files==original && late.stops==1,"error sobrevenido en emision deja una transferencia HTTP incompleta");
}
void verifyAppend(){
 const std::string oldRow="01/11/2026 12:00:00,24.0,50,,,\r\n";
 const std::string prefix=header()+oldRow;
 const std::string legacy="FechaHora,Temperatura,Hum.edad\r\n31/10/2026 12:00:00,23.0,48\r\n";
 const String date="18/11/2026 12:05:00";
 const std::string newRow=date+",26.0,51,,,\r\n";
 auto boot=[&](const std::string &active){
   reset();
   SPIFFS.files[LOG_FILE]=active;
   SPIFFS.files[LEGACY_LOG_FILE]=legacy;
   iniciarLog();
   check(csvReady && csvReadable,"historial disponible al inicio del caso");
 };
 for(const auto fault:{RowFault::LostOnFlush,RowFault::ExtraByte,RowFault::ChangedDigit,
                       RowFault::MissingLF,RowFault::ChangedCR,RowFault::Reopen,RowFault::Read,RowFault::Seek}){
   boot(prefix);
   SPIFFS.rowFault=fault;
   agregarRegistroLog(date,26,51);
   const auto stored=SPIFFS.files;
   const auto &active=stored.at(LOG_FILE);
   check(SPIFFS.rowClosed && !csvReady && !csvReadable && logLines==1,"rechaza escritura completa si la relectura falla");
   check(std::string(primeraFechaCSV)=="31/10/2026" && std::string(ultimaFechaCSV)=="01/11/2026","fechas confirmadas intactas");
   check(active.compare(0,prefix.size(),prefix)==0 && stored.at(LEGACY_LOG_FILE)==legacy,"conserva cada byte anterior");
   if(fault==RowFault::LostOnFlush)check(active==prefix,"write completo y flush silencioso sin datos nuevos");
   if(fault==RowFault::ChangedDigit || fault==RowFault::ChangedCR)
     check(active.size()==prefix.size()+newRow.size() && active!=prefix+newRow,"alteracion de igual longitud");
   const size_t writes=SPIFFS.writes;
   agregarRegistroLog(date,26,51);
   check(SPIFFS.files==stored && SPIFFS.writes==writes && SPIFFS.renames==0,"sin reintento ni rotacion");
   SPIFFS.rowFault=RowFault::None;
   iniciarLog();
   check(SPIFFS.files==stored,"el reinicio no reescribe la muestra");
   if(fault==RowFault::MissingLF || fault==RowFault::ExtraByte)check(!csvReady,"cola incompleta conservada al reiniciar");
   if(fault==RowFault::LostOnFlush)check(csvReady && logLines==1,"reinicio solo cuenta lo legible");
   if(fault==RowFault::Read || fault==RowFault::Reopen || fault==RowFault::Seek)
     check(csvReady && logLines==2 && active==prefix+newRow,"reinicio cuenta la fila integra una vez");
 }
 boot(prefix);
 const auto initialReads=SPIFFS.reads;
 agregarRegistroLog(date,26,51);
 check(csvReady && csvReadable && logLines==2 && std::string(ultimaFechaCSV)=="18/11/2026" &&
       SPIFFS.files.at(LOG_FILE)==prefix+newRow,"fila exacta legible actualiza contador y fecha");
 check(SPIFFS.writes==1 && SPIFFS.reads-initialReads==newRow.size() &&
       SPIFFS.firstVerifiedOffset==prefix.size(),"una escritura y solo se leen los bytes nuevos");
 boot(prefix);
 SPIFFS.shortWrite=true;agregarRegistroLog(date,26,51);
 check(!csvReady && logLines==1 && std::string(ultimaFechaCSV)=="01/11/2026" && SPIFFS.renames==0 &&
       SPIFFS.files.at(LOG_FILE)==prefix+newRow.substr(0,10),"escritura corta preserva registros y cache");
 boot(prefix);
 SPIFFS.full=true;agregarRegistroLog(date,26,51);
 check(csvReady && SPIFFS.writes==0 && SPIFFS.files.at(LOG_FILE)==prefix && logLines==1,"sin espacio no se toca el archivo");
 SPIFFS.full=false;SPIFFS.failFstat=LOG_FILE;agregarRegistroLog(date,26,51);
 check(!csvReady && SPIFFS.writes==0 && SPIFFS.files.at(LOG_FILE)==prefix,"tamano inicial ambiguo suspende antes de escribir");

 std::string nearlyFull=header();
 for(unsigned long i=0;i<MAX_LOG_LINES-1;++i)nearlyFull+=oldRow;
 boot(nearlyFull);
 SPIFFS.rowFault=RowFault::LostOnFlush;agregarRegistroLog(date,26,51);
 check(!csvReady && logLines==MAX_LOG_LINES-1 && SPIFFS.renames==0 &&
       SPIFFS.files.at(LOG_FILE)==nearlyFull,"ultima fila sin confirmar no inicia rotacion");
 SPIFFS.rowFault=RowFault::None;iniciarLog();
 // Una fila con clima ocupa más de un bloque de comparación.
 tempApi=24;humApi=61;weatherLastSuccessTime=1792311000;
 char expected[WeatherCsv::ROW_SIZE];
 const size_t length=WeatherCsv::row(expected,sizeof(expected),date.c_str(),26,51,tempApi,humApi,weatherLastSuccessTime);
 agregarRegistroLog(date,26,51);
 check(length>32 && SPIFFS.firstVerifiedOffset==nearlyFull.size() && SPIFFS.verifiedBytes==length,
       "relectura acotada a toda la fila nueva incluido CRLF");
 check(csvReady && logLines==0 && SPIFFS.files.at(LOG_FILE)==header() &&
       SPIFFS.renames==2 && SPIFFS.files.at(LEGACY_LOG_FILE)==legacy,"la fila confirmada habilita la rotacion normal");

 const std::string full=nearlyFull+oldRow;
 boot(full);
 SPIFFS.rowFault=RowFault::LostOnFlush;agregarRegistroLog(date,26,51);
 check(!csvReady && logLines==MAX_LOG_LINES && std::string(ultimaFechaCSV)=="01/11/2026" &&
       SPIFFS.files.at(LOG_BACKUP_FILE)==full && SPIFFS.files.at(LOG_FILE)==header(),"primera fila nueva fallida conserva el respaldo lleno");
 const auto protectedFiles=SPIFFS.files;
 SPIFFS.rowFault=RowFault::None;iniciarLog();
 check(!csvReady && SPIFFS.files==protectedFiles,"recuperacion ambigua conserva ambos archivos y el legado");
}
void verifyRecovery(){
 const std::string row="18/11/2026 12:00:00,25.0,50,,,\r\n";
 const std::string valid=header()+row;
 const std::string broken=valid+"18/11/2026 12:";
 auto preservedOnTwoBoots=[](){
   const auto original=SPIFFS.files;
   for(int boot=0;boot<2;++boot){
     iniciarLog();
     agregarRegistroLog("18/11/2026 12:05:00",26,51);
     check(!csvReady && !csvReadable && SPIFFS.files==original,"dos arranques ambiguos conservan todos los bytes");
   }
 };
 reset();iniciarLog();check(csvReady && SPIFFS.files.at(LOG_FILE)==header(),"primera creacion exclusiva");
 SPIFFS.files[LOG_FILE]=valid;SPIFFS.falseExists=LOG_FILE;
 check(!SPIFFS.exists(LOG_FILE),"exists da falso aunque exista");
 iniciarLog();check(csvReady && logLines==1 && SPIFFS.files.at(LOG_FILE)==valid,"stat identifica el activo real");
 SPIFFS.falseMissing=LOG_FILE;preservedOnTwoBoots(); // El destino de createExclusive ya existe.
 for(const char *path:{LOG_FILE,LOG_BACKUP_FILE,LOG_TEMP_FILE,LEGACY_LOG_FILE}){
   reset();SPIFFS.files[LOG_FILE]=valid;SPIFFS.failStat=path;preservedOnTwoBoots();
 }
 reset();SPIFFS.files[LOG_FILE]=valid;SPIFFS.failFstat=LOG_FILE;preservedOnTwoBoots();
 reset();SPIFFS.files[LOG_FILE]="";SPIFFS.failFstat=LOG_FILE;preservedOnTwoBoots();
 SPIFFS.failFstat.clear();iniciarLog();check(csvReady && SPIFFS.files.at(LOG_FILE)==header(),"cero real comprobado");
 for(const auto &active:{header(),valid,broken}){
   for(const auto &backup:{valid,broken}){
     reset();SPIFFS.files[LOG_FILE]=active;SPIFFS.files[LOG_BACKUP_FILE]=backup;preservedOnTwoBoots();
   }
 }
 reset();SPIFFS.files[LOG_FILE]=valid;SPIFFS.files[LOG_TEMP_FILE]=broken;preservedOnTwoBoots();
 reset();SPIFFS.files[LOG_BACKUP_FILE]=broken;SPIFFS.files[LOG_TEMP_FILE]=header();preservedOnTwoBoots();
 reset();SPIFFS.files[LOG_BACKUP_FILE]=valid;SPIFFS.denyRenameFrom=LOG_BACKUP_FILE;preservedOnTwoBoots();
 reset();SPIFFS.files[LOG_BACKUP_FILE]=valid;SPIFFS.files[LOG_FILE]=broken;SPIFFS.falseMissing=LOG_FILE;
 preservedOnTwoBoots(); // El rename tampoco reemplaza el destino si aparece ocupado.
 for(const auto &tail:{row,std::string("parcial")}){
   reset();SPIFFS.files[LOG_FILE]=valid;SPIFFS.installedTail=tail;
   check(!rotarCSV() && SPIFFS.files.at(LOG_BACKUP_FILE)==valid &&
         SPIFFS.files.at(LOG_FILE)==header()+tail,"ni filas validas ni colas truncadas prueban que el reemplazo sea nuevo");
   preservedOnTwoBoots();
 }
 reset();std::string full=header();
 for(unsigned long i=0;i<MAX_LOG_LINES;++i)full+=row;
 SPIFFS.files[LOG_BACKUP_FILE]=full;SPIFFS.files[LOG_TEMP_FILE]=header();
 iniciarLog();check(csvReady && logLines==MAX_LOG_LINES && SPIFFS.files.at(LOG_FILE)==full,"restaura respaldo lleno sin rotar al arrancar");
 iniciarLog();check(csvReady && logLines==MAX_LOG_LINES && SPIFFS.files.at(LOG_FILE)==full,"segundo arranque conserva miles de registros");
 agregarRegistroLog("18/11/2026 12:05:00",26,51);
 check(csvReady && logLines==1 && SPIFFS.files.at(LOG_FILE)==header()+"18/11/2026 12:05:00,26.0,51,,,\r\n","siguiente muestra reanuda la rotacion normal");
}
void rejected(const char *request,const char *key,const std::string &headers,int status,bool storage=true,uint32_t byteDelay=0,bool keepOpen=true){
 reset();iniciarLog();SPIFFS.files[LOG_FILE]+="01/11/2026 12:00:00,20,50,,,\r\n";
 auto original=SPIFFS.files;auto operations=SPIFFS.operations;
 spiffsOk=storage;
 Client client;client.incoming=headers;client.byteDelay=byteDelay;client.keepOpen=keepOpen;
 csvClear(client,request,key);
 check(SPIFFS.files==original && SPIFFS.operations==operations,"rechazo antes de cualquier acceso SPIFFS");
 check(status ? client.response.find(" "+std::to_string(status)+" ")!=std::string::npos : client.response.empty(),"HTTP de rechazo esperado si sigue conectado");
 check(client.stops==1,"se cierra la solicitud rechazada");
 check(client.response.find("fixture-clear-password")==std::string::npos,"respuesta no revela clave");
 check(ticks<=1000,"plazo total de autorizacion acotado");
}
int main(){
 verifyStorageDiagnostics();
 verifyCsvDownloads();
 verifyAppend();
 verifyRecovery();
 reset();
 std::string original="FechaHora,Temperatura,Hum.edad\r\n";
 for(int i=0;i<5291;++i)original+=(i==5290?"18/10/2026 12:00:00,24.0,50\r\n":"01/10/2026 12:00:00,20.0,40\r\n");
 SPIFFS.files[LEGACY_LOG_FILE]=original;
 iniciarLog();
 check(csvReady && logLines==0,"arranque prepara v2");
 check(SPIFFS.files.at(LEGACY_LOG_FILE)==original,"5292 lineas legadas intactas byte a byte");
 check(SPIFFS.files.at(LOG_FILE)==header(),"cabecera nueva de seis columnas");
 const size_t reads=SPIFFS.reads;String first,last;
 for(int i=0;i<10;++i)obtenerFechasCSV(first,last);
 check(first=="01/10/2026" && last=="18/10/2026" && SPIFFS.reads==reads,"csvinfo sin acceso al archivo");
 check(obtenerNombreCSV()=="historial_20261001_20261018.csv" && SPIFFS.reads==reads,"nombre combinado sin recorrido");
 agregarRegistroLog("01/11/2026 12:00:00",25.1f,51);
 check(SPIFFS.files.at(LOG_FILE)==header()+"01/11/2026 12:00:00,25.1,51,,,\r\n","local sin API: tres campos exteriores vacios");
 tempApi=0;humApi=0;weatherLastSuccessTime=1792311000;
 char stamp[20];auto date=localtime(&weatherLastSuccessTime);strftime(stamp,sizeof(stamp),"%d/%m/%Y %H:%M:%S",date);
 agregarRegistroLog("01/11/2026 12:05:00",26,52);
 check(SPIFFS.files.at(LOG_FILE).find(std::string(",26.0,52,0.0,0,")+stamp+"\r\n")!=std::string::npos,"cero meteorologico real no equivale a ausente");
 tempApi=32.4f;humApi=64;
 agregarRegistroLog("01/11/2026 12:10:00",26,53);
 // Un fallo externo no modifica las variables del ultimo exito.
 agregarRegistroLog("01/11/2026 12:15:00",27,54);
 check(SPIFFS.files.at(LOG_FILE).find(std::string(",27.0,54,32.4,64,")+stamp)!=std::string::npos,"repite ultimo clima y fecha original sin nueva consulta");
 const auto saved=SPIFFS.files;
 SPIFFS.denyOpen=LOG_FILE;agregarRegistroLog("02/11/2026 12:00:00",30,60);
 check(SPIFFS.files==saved && logLines==4,"error abrir no cambia registros");SPIFFS.denyOpen.clear();
 SPIFFS.full=true;agregarRegistroLog("02/11/2026 12:00:00",30,60);
 check(SPIFFS.files==saved && csvReady,"sin espacio no borra ni bloquea intentos futuros");SPIFFS.full=false;
 SPIFFS.infoOk=false;agregarRegistroLog("02/11/2026 12:00:00",30,60);
 check(SPIFFS.files==saved,"error info conserva datos");SPIFFS.infoOk=true;
 spiffsOk=false;agregarRegistroLog("02/11/2026 12:00:00",30,60);check(SPIFFS.files==saved,"sin montaje no escribe");spiffsOk=true;
 Client download;download.maxWrite=7;csvDownload(download);
 check(download.stops==1 && download.response.find("HTTP/1.1 200 OK")==0,"descarga HTTP");
 auto body=download.response.substr(download.response.find("\r\n\r\n")+4);
 check(body.find(header())==0,"un solo encabezado de seis columnas");
 check(body.find("18/10/2026 12:00:00,24.0,50,,,\r\n")!=std::string::npos,"exporta legado con celdas vacias");
 check(body.find(std::string(",27.0,54,32.4,64,")+stamp)!=std::string::npos,"exporta meteorologia y fecha");
 check(SPIFFS.files==saved,"descarga no altera archivos");
 iniciarLog();check(csvReady && logLines==4 && std::string(ultimaFechaCSV)=="01/11/2026","reinicio conserva resumen de ambos");
 logLines=MAX_LOG_LINES-1;agregarRegistroLog("02/11/2026 12:00:00",30,60);
 check(csvReady && logLines==0 && SPIFFS.files.at(LOG_FILE)==header(),"rotacion v2 conserva limite original");
 check(SPIFFS.files.at(LEGACY_LOG_FILE)==original && std::string(ultimaFechaCSV)=="18/10/2026","rotacion no elimina legado y restaura fechas");
 check(!SPIFFS.exists(LOG_TEMP_FILE) && !SPIFFS.exists(LOG_BACKUP_FILE),"rotacion completa limpia auxiliares");
 agregarRegistroLog("03/11/2026 12:00:00",31,61);
 auto full=SPIFFS.files.at(LOG_FILE);
 SPIFFS.denyWrite=LOG_TEMP_FILE;check(!rotarCSV(),"fallo crear reemplazo");
 check(SPIFFS.files.at(LOG_FILE)==full && SPIFFS.files.at(LEGACY_LOG_FILE)==original,"error reemplazo conserva fuente");SPIFFS.denyWrite.clear();
 SPIFFS.denyRenameFrom=LOG_TEMP_FILE;check(!rotarCSV(),"fallo rename reemplazo");
 check(SPIFFS.files.at(LOG_FILE)==full,"revierte rename al archivo completo");SPIFFS.denyRenameFrom.clear();
 // Simular corte entre los dos rename: solo respaldo y temporal.
 SPIFFS.files[LOG_BACKUP_FILE]=full;SPIFFS.files.erase(LOG_FILE);SPIFFS.files[LOG_TEMP_FILE]=header();
 iniciarLog();check(csvReady && SPIFFS.files.at(LOG_FILE)==full && !SPIFFS.exists(LOG_BACKUP_FILE),"recupera corte tras apartar archivo completo");
 // Corte tras instalar la cabecera: el arranque no puede probar el origen del respaldo.
 SPIFFS.files[LOG_BACKUP_FILE]=full;SPIFFS.files[LOG_FILE]=header();
 auto both=SPIFFS.files;iniciarLog();check(!csvReady && SPIFFS.files==both,"conserva el respaldo y el reemplazo completo");
 SPIFFS.files[LOG_BACKUP_FILE]=full;SPIFFS.files[LOG_FILE]="cabecera incompleta";
 auto ambiguous=SPIFFS.files;iniciarLog();check(!csvReady && SPIFFS.files==ambiguous,"estado ambiguo no destruye archivos");
 SPIFFS.files.erase(LOG_BACKUP_FILE);SPIFFS.files[LOG_FILE]=header();iniciarLog();
 SPIFFS.shortWrite=true;agregarRegistroLog("04/11/2026 12:00:00",25,50);
 check(!csvReady && logLines==0,"escritura parcial suspende append sin concatenar filas");
 auto partial=SPIFFS.files.at(LOG_FILE);SPIFFS.shortWrite=false;
 agregarRegistroLog("04/11/2026 12:05:00",25,50);check(SPIFFS.files.at(LOG_FILE)==partial,"no altera fila interrumpida");
 iniciarLog();check(!csvReady && SPIFFS.files.at(LOG_FILE)==partial,"reinicio detecta fila incompleta");
 Client partialDownload;csvDownload(partialDownload);check(partialDownload.response.find("X-CSV-Estado: parcial")!=std::string::npos,"descarga el legado valido anterior a la primera fila nueva truncada");
 Client clear;csvClear(clear);
 check(clear.response.find("200 OK")!=std::string::npos && csvReady && !SPIFFS.exists(LEGACY_LOG_FILE),"clear explicito elimina ambos y crea seis columnas");
 check(SPIFFS.files.at(LOG_FILE)==header() && !primeraFechaCSV[0] && !ultimaFechaCSV[0],"clear restablece fechas");
 SPIFFS.files[LEGACY_LOG_FILE]=original;iniciarLog();SPIFFS.denyRemove=LEGACY_LOG_FILE;
 Client denied;csvClear(denied);check(denied.response.find("500 Internal Server Error")!=std::string::npos && SPIFFS.files.at(LEGACY_LOG_FILE)==original,"clear fallido responde error sin falso exito");
 reset();SPIFFS.files[LEGACY_LOG_FILE]="";SPIFFS.files[LOG_FILE]="";iniciarLog();
 check(csvReady && SPIFFS.files.at(LEGACY_LOG_FILE).empty() && SPIFFS.files.at(LOG_FILE)==header(),"archivos vacios sin perdida");
 reset();SPIFFS.denyOpen=LOG_FILE;iniciarLog();check(!csvReady,"fallo crear archivo sin datos ficticios");
 reset();SPIFFS.files[LEGACY_LOG_FILE]="formato desconocido\r\n";auto unknown=SPIFFS.files.at(LEGACY_LOG_FILE);iniciarLog();
 check(!csvReady && SPIFFS.files.at(LEGACY_LOG_FILE)==unknown,"cabecera desconocida preservada");
 Client bad;csvDownload(bad);check(bad.response.find("500 Internal Server Error")!=std::string::npos,"descarga rechaza cabecera desconocida");
 const char *post="POST /clearcsv HTTP/1.1";
 const char *key="fixture-clear-password";
 const std::string valid="Authorization: Bearer fixture-clear-password\r\n\r\n";
 check(CSV_CLEAR_PASSWORD[0]=='\0',"sin configuracion local la clave predeterminada esta vacia");
 check(CsvClearAuth::isRequest(post) && CsvClearAuth::isRequest("GET /clearcsv HTTP/1.1"),"GET y POST reconocidos");
 check(!CsvClearAuth::isRequest("GET /clearcsv-other HTTP/1.1"),"ruta exacta");
 rejected("GET /clearcsv HTTP/1.1",key,valid,405);
 rejected("PUT /clearcsv HTTP/1.1",key,valid,405);
 rejected("POST /clearcsv?key=fixture HTTP/1.1",key,valid,400);
 rejected(post,"",valid,503);
 rejected(post,std::string(65,'x').c_str(),valid,503);
 rejected(post,"fixture with spaces",valid,503);
 rejected(post,key,"Host: fixture\r\n\r\n",403);
 rejected(post,key,"Authorization: Bearer incorrect-fixture\r\n\r\n",403);
 rejected(post,key,valid,503,false);
 rejected(post,key,valid.substr(0,valid.size()-2)+valid,400);
 rejected(post,key,"Content-Length: 1\r\n"+valid,400);
 rejected(post,key,"Transfer-Encoding: chunked\r\n"+valid,400);
 rejected(post,key,"X-Large: "+std::string(300,'x')+"\r\n"+valid,431);
 std::string many;for(int i=0;i<120;++i)many+="X-Extra: fixture\r\n";
 rejected(post,key,many+valid,431);
 rejected(post,key,"Host: fixture\r\n",408);
 rejected(post,key,valid,408,true,600);
 rejected(post,key,"Authorization: Bearer fixture",0,true,0,false);
 reset();iniciarLog();SPIFFS.files[LEGACY_LOG_FILE]="historial fixture";
 Client authorized;authorized.incoming="aUtHoRiZaTiOn: Bearer fixture-clear-password\r\nContent-Length: 0\r\n\r\n";
 csvClear(authorized);
 check(authorized.response.find("200 OK")!=std::string::npos && !SPIFFS.exists(LEGACY_LOG_FILE) && SPIFFS.files.at(LOG_FILE)==header(),"POST autorizado conserva borrado y recreacion");
 std::cout<<"PASS: "<<checks<<" verificaciones CSV/clima: legado 5292 lineas, vacios/ceros/fecha, descarga, cache, espacio, errores, rotacion y recuperacion.\n";
}
'''
parts=[prefix]
parts.append('WeatherCsv::StorageState csvStorageState = WeatherCsv::StorageState::Unconfirmed;')
for name in ['reiniciarFechasCSV','registrarFechaCSV','escribirCabeceraVaciaCSV','crearCabeceraCSV','cabeceraNuevaValida','prepararRotacionCSV','finalizarRotacionCSV','rotarCSV','resumirCSV','aplicarResumenCSV','prepararHistorialCSV','iniciarLog','verificarFilaCSV','informarAlmacenamientoCSV','agregarRegistroLog','obtenerNombreCSV','obtenerFechasCSV']:
    parts.append(function(name))
reception = source.split('  char requestLine[HttpRequest::MAX_REQUEST_BYTES + 1];',1)[1].split('  PERF_HTTP_PHASE(Preparacion);',1)[0]
reception = '  char requestLine[HttpRequest::MAX_REQUEST_BYTES + 1];' + reception.replace('CSV_CLEAR_PASSWORD','key')
parts+=['void csvDownload(Client &client) {\n'+route('csv','clearcsv')+'\n}\n',
        'void csvClear(Client &client,const char *request="POST /clearcsv HTTP/1.1",const char *key="fixture-clear-password") {\n'
        'client.incoming=std::string(request)+"\\r\\n"+client.incoming;\nconst uint32_t receptionStarted=millis();\n'
        +reception+'if (clearStatus) {\n'+route('clearcsv','csvinfo')+'\n}\n}\n',suffix]
args.output.mkdir(parents=True,exist_ok=True)
cpp=args.output/'csv_date_cache_under_test.cpp'
cpp.write_text('\n'.join(parts),encoding='utf-8')
binary=cpp.with_suffix('.exe')
include=str(root/'ESP8266_DHT22')
if Path(args.compiler).stem.lower()=='cl':
    cmd=[args.compiler,'/nologo','/std:c++17','/EHsc','/W4','/WX','/utf-8','/I'+include,str(cpp),'/Fo:'+str(cpp.with_suffix('.obj')),'/Fe:'+str(binary)]
else:
    cmd=[args.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-I'+include,str(cpp),'-o',str(binary)]
subprocess.run(cmd,check=True)
subprocess.run([str(binary)],check=True)
