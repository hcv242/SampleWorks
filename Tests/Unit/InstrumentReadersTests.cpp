/*
  ==============================================================================

    InstrumentReadersTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================

    Builds small SF2, DLS, GigaStudio (compressed 16-bit, 24-bit stereo,
    uncompressed), SFZ and Akai S1000 files with known audio, names, root
    notes, tuning and loops, reads them back with InstrumentReaders and checks
    every value; and checks the WAV written for an extracted sample.
    (The GigaStudio decompressor was also compared byte for byte with
    ConvertWithMoss's GigDecompressor on 160 random streams while porting.)
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "Utils/InstrumentReaders.h"
#include "Instrument/InstrumentModel.h"
#include <unordered_map>

namespace
{
using namespace sampleworks::instruments;
using juce::MemoryOutputStream;
struct W { MemoryOutputStream m; void u8(int v){m.writeByte((char)v);} void u16(int v){m.writeShort((short)v);} void u32(juce::uint32 v){m.writeInt((int)v);} void s(const char*t,int len){ for(int i=0;i<len;++i) m.writeByte(i<(int)strlen(t)?t[i]:0);} void raw(const void*d,size_t n){m.write(d,n);} };
static juce::MemoryBlock chunk(const char* id, const juce::MemoryBlock& data){ W w; w.s(id,4); w.u32((juce::uint32)data.getSize()); w.raw(data.getData(),data.getSize()); if(data.getSize()&1) w.u8(0); return w.m.getMemoryBlock(); }
static juce::MemoryBlock list(const char* listId, const char* type, std::initializer_list<juce::MemoryBlock> subs){ W b; b.s(type,4); for(auto& s:subs) b.raw(s.getData(),s.getSize()); return chunk(listId,b.m.getMemoryBlock()); }
static juce::MemoryBlock bytes(std::function<void(W&)> f){ W w; f(w); return w.m.getMemoryBlock(); }
static void save(const juce::File& f, const juce::MemoryBlock& b){ f.replaceWithData(b.getData(), b.getSize()); }
static float sine(int i,double per,double amp=0.5){ return (float)(amp*std::sin(2*M_PI*i/per)); }


static void putLE16(juce::MemoryBlock& b, size_t o, int v){ auto* p=(juce::uint8*)b.getData(); p[o]=(juce::uint8)v; p[o+1]=(juce::uint8)(v>>8); }
static void putLE32(juce::MemoryBlock& b, size_t o, juce::uint32 v){ putLE16(b,o,(int)(v&0xFFFF)); putLE16(b,o+2,(int)(v>>16)); }
static void putBE32(juce::MemoryBlock& b, size_t o, juce::uint32 v){ auto* p=(juce::uint8*)b.getData(); p[o]=(juce::uint8)(v>>24); p[o+1]=(juce::uint8)(v>>16); p[o+2]=(juce::uint8)(v>>8); p[o+3]=(juce::uint8)v; }
static void putBE16(juce::MemoryBlock& b, size_t o, int v){ auto* p=(juce::uint8*)b.getData(); p[o]=(juce::uint8)(v>>8); p[o+1]=(juce::uint8)v; }
static void putText(juce::MemoryBlock& b, size_t o, const char* t){ std::memcpy((char*)b.getData()+o, t, strlen(t)); }
static void writeWav(const juce::File& f, int n, double per, int root=-1){ f.deleteFile(); juce::WavAudioFormat wav; juce::AudioBuffer<float> b(1,n); for(int i=0;i<n;++i) b.setSample(0,i,sine(i,per)); std::unordered_map<juce::String,juce::String> m; if(root>=0){ m["MidiUnityNote"]=juce::String(root); m["NumSampleLoops"]="0"; } std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(f); auto wr=wav.createWriterFor(os, juce::AudioFormatWriterOptions{}.withSampleRate(44100).withNumChannels(1).withBitsPerSample(16).withMetadataValues(m)); wr->writeFromAudioSampleBuffer(b,0,n); }
/** An E4B bank with one E3S1 sample: 'Piano_C3', looped 100..299, 22050 Hz. */
static juce::MemoryBlock makeE4Bank(int frames){
  const juce::uint32 chunk=94+(juce::uint32)frames*2; juce::MemoryBlock b(12+8+chunk,true);
  putText(b,0,"FORM"); putBE32(b,4,(juce::uint32)b.getSize()-8); putText(b,8,"E4B0"); putText(b,12,"E3S1"); putBE32(b,16,chunk);
  const size_t h=20; putBE16(b,h,1); putText(b,h+2,"Piano_C3"); putLE32(b,h+38,92+100*2); putLE32(b,h+46,92+299*2); putLE32(b,h+54,22050);
  putLE16(b,h+58,juce::roundToInt(768.0*std::log2(22050/44100.0))+32); putLE16(b,h+60,0x21);
  for(int i=0;i<frames;++i) putLE16(b,h+94+(size_t)i*2,(int)(sine(i,50)*30000)); return b; }
/** An Emulator X sample file (.ebl) with one mono sample. */
static juce::MemoryBlock makeEbl(const char* name, int frames, int loopStart, int loopEnd){
  const size_t toc=20, chunk=toc+78, payload=chunk+10; const size_t payloadSize=188+(size_t)frames*2;
  juce::MemoryBlock b(payload+payloadSize,true);
  putText(b,0,"FORM"); putBE32(b,4,(juce::uint32)b.getSize()-8); putText(b,8,"E5B0"); putText(b,12,"TOC2"); putBE32(b,16,78);
  putText(b,toc,"E5S1"); putBE32(b,toc+4,(juce::uint32)payloadSize); putBE32(b,toc+8,(juce::uint32)chunk); putBE16(b,toc+12,1);
  putText(b,chunk,"E5S1"); putBE32(b,chunk+4,(juce::uint32)payloadSize+2);
  for(size_t i=0;i<strlen(name);++i) putLE16(b,payload+4+i*2,name[i]);
  putLE32(b,payload+72,188); putLE32(b,payload+76,188); putLE32(b,payload+80,188+(juce::uint32)frames*2); putLE32(b,payload+84,188+(juce::uint32)frames*2);
  putLE32(b,payload+88,188+(juce::uint32)loopStart*2); putLE32(b,payload+96,188+(juce::uint32)loopEnd*2); putLE32(b,payload+104,48000); putLE16(b,payload+110,1); ((juce::uint8*)b.getData())[payload+115]=2;
  for(int i=0;i<frames;++i) putLE16(b,payload+188+(size_t)i*2,(int)(sine(i,30)*20000)); return b; }
static std::vector<ExtractedSample> readAll(const juce::File& f, juce::Result& r){ std::vector<ExtractedSample> v; r=readInstrument(f,[&](ExtractedSample& s){ v.push_back(std::move(s)); return true;}); return v; }

}

class InstrumentReadersTests : public juce::UnitTest
{
public:
    InstrumentReadersTests() : juce::UnitTest("InstrumentReaders", "Integration") {}

    void runTest() override
    {
        beginTest("SF2, DLS, GIG, SFZ and Akai S1000 samples, loops and root notes");
#define CHECK(c) expect((c), #c)


 auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SampleWorksInstrumentReaderTests").getNonexistentSibling(); dir.createDirectory();
 // ---------- SF2: mono looped + stereo pair
 {
  const int n=1000; std::vector<short> mono(n), L(n), R(n);
  for(int i=0;i<n;++i){ mono[i]=(short)(sine(i,100)*32767); L[i]=(short)(sine(i,50)*32767); R[i]=(short)(sine(i,25)*32767);} 
  auto smpl=bytes([&](W& w){ for(auto v:mono) w.u16(v); for(int i=0;i<46;++i) w.u16(0); for(auto v:L) w.u16(v); for(int i=0;i<46;++i) w.u16(0); for(auto v:R) w.u16(v); for(int i=0;i<46;++i) w.u16(0);});
  auto shdr=bytes([&](W& w){
    auto hdr=[&](const char* nm, juce::uint32 st, juce::uint32 en, juce::uint32 ls, juce::uint32 le, int pitch, int corr, int link, int type){ w.s(nm,20); w.u32(st); w.u32(en); w.u32(ls); w.u32(le); w.u32(32000); w.u8(pitch); w.u8(corr); w.u16(link); w.u16(type);} ;
    hdr("Flute C4",0,n,200,800,60,-10,0,1);
    hdr("Pad L",n+46,2*n+46,0,0,57,0,2,4);
    hdr("Pad R",2*n+92,3*n+92,0,0,57,0,1,2);
    hdr("EOS",0,0,0,0,0,0,0,0);});
  save(dir.getChildFile("t.sf2"), list("RIFF","sfbk",{ list("LIST","INFO",{chunk("ifil",bytes([](W& w){w.u16(2);w.u16(1);}))}), list("LIST","sdta",{chunk("smpl",smpl)}), list("LIST","pdta",{chunk("shdr",shdr)}) }));
  juce::Result r=juce::Result::ok(); auto v=readAll(dir.getChildFile("t.sf2"),r);
  CHECK(r.wasOk()); CHECK(v.size()==2);
  if(v.size()==2){ CHECK(v[0].name=="Flute C4"); CHECK(v[0].audio.getNumChannels()==1); CHECK(v[0].audio.getNumSamples()==n); CHECK(v[0].rootNote==60); CHECK(v[0].fineTuneCents==10); CHECK(v[0].loopStart==200 && v[0].loopEnd==799); CHECK(std::abs(v[0].audio.getSample(0,25)-mono[25]/32768.f)<1e-6); CHECK(v[0].sampleRate==32000);
   CHECK(v[1].audio.getNumChannels()==2); CHECK(std::abs(v[1].audio.getSample(1,10)-R[10]/32768.f)<1e-6); CHECK(std::abs(v[1].audio.getSample(0,10)-L[10]/32768.f)<1e-6); CHECK(v[1].loopStart==-1);} 
 }
 // ---------- DLS: 8-bit with wsmp loop
 {
  const int n=500;
  auto wave=list("LIST","wave",{ chunk("fmt ",bytes([](W& w){w.u16(1);w.u16(1);w.u32(22050);w.u32(22050);w.u16(1);w.u16(8);})),
     chunk("wsmp",bytes([](W& w){w.u32(20);w.u16(64);w.u16(0);w.u32(0);w.u32(0);w.u32(1); w.u32(16);w.u32(0);w.u32(100);w.u32(300);})),
     chunk("data",bytes([&](W& w){ for(int i=0;i<n;++i) w.u8(128+(int)(sine(i,50)*100)); })),
     list("LIST","INFO",{chunk("INAM",bytes([](W& w){w.s("Bell",5);}))}) });
  save(dir.getChildFile("t.dls"), list("RIFF","DLS ",{ list("LIST","wvpl",{wave}) }));
  juce::Result r=juce::Result::ok(); auto v=readAll(dir.getChildFile("t.dls"),r);
  CHECK(r.wasOk()); CHECK(v.size()==1);
  if(v.size()==1){ CHECK(v[0].name=="Bell"); CHECK(v[0].rootNote==64); CHECK(v[0].loopStart==100&&v[0].loopEnd==399); CHECK(v[0].audio.getNumSamples()==n); CHECK(std::abs(v[0].audio.getSample(0,12)-((int)(sine(12,50)*100))/128.f)<1e-6);} 
 }
 // ---------- GIG: compressed 16-bit mono (mode 1) + 24-bit stereo mode 2 (uncompressed frames)
 {
  const int n=3000; std::vector<int> x(n); for(int i=0;i<n;++i) x[i]=(int)(sine(i,400,0.1)*32767);
  // encode mode-1 frames
  auto comp=bytes([&](W& w){ int pos=0; while(pos<n){ int cnt=std::min(2048,n-pos); w.u8(1); int y=x[pos], dy=0; w.u16(y); w.u16(dy); 
     // decoder: dy -= d; y -= dy -> must produce x[pos+i]
     for(int i=0;i<cnt;++i){ int ndy=y-x[pos+i]; int d=dy-ndy; jassert(d>=-128&&d<=127); w.u8(d); dy=ndy; y=x[pos+i]; }
     pos+=cnt; } });
  auto wave1=list("LIST","wave",{ chunk("fmt ",bytes([](W& w){w.u16(1);w.u16(1);w.u32(44100);w.u32(88200);w.u16(2);w.u16(16);})),
     chunk("ewav",bytes([](W& w){ for(int i=0;i<20;++i) w.u32(0);})),
     chunk("smpl",bytes([](W& w){ w.u32(0);w.u32(0);w.u32(22675);w.u32(48);w.u32(0x80000000u);w.u32(0);w.u32(0);w.u32(1);w.u32(0); w.u32(0);w.u32(1);w.u32(500);w.u32(1499);w.u32(0);w.u32(0);})),
     chunk("data",comp), list("LIST","INFO",{chunk("INAM",bytes([](W& w){w.s("Cello C3",64);}))}) });
  // 24-bit stereo, mode 2 frames (256 samples, left then right)
  const int m=300; std::vector<int> l(m), rr(m); for(int i=0;i<m;++i){ l[i]=(int)(sine(i,30)*8388607); rr[i]=-l[i]/2; }
  auto comp24=bytes([&](W& w){ int pos=0; while(pos<m){ int cnt=std::min(256,m-pos); w.u8(2); w.u8(2); for(int i=0;i<cnt;++i){int v=l[pos+i]; w.u8(v);w.u8(v>>8);w.u8(v>>16);} for(int i=0;i<cnt;++i){int v=rr[pos+i]; w.u8(v);w.u8(v>>8);w.u8(v>>16);} pos+=cnt; } });
  auto wave2=list("LIST","wave",{ chunk("fmt ",bytes([](W& w){w.u16(1);w.u16(2);w.u32(48000);w.u32(288000);w.u16(6);w.u16(24);})),
     chunk("ewav",bytes([](W& w){ for(int i=0;i<25;++i) w.u32(0);})), chunk("data",comp24) });
  // uncompressed 16-bit stereo
  auto wave3=list("LIST","wave",{ chunk("fmt ",bytes([](W& w){w.u16(1);w.u16(2);w.u32(44100);w.u32(176400);w.u16(4);w.u16(16);})), chunk("data",bytes([](W& w){ for(int i=0;i<100;++i){w.u16(i*100);w.u16(-i*100);} })) });
  save(dir.getChildFile("t.gig"), list("RIFF","DLS ",{ chunk("vers",bytes([](W& w){w.u32(0x00030000);w.u32(0);})), list("LIST","wvpl",{wave1,wave2,wave3}) }));
  juce::Result r=juce::Result::ok(); auto v=readAll(dir.getChildFile("t.gig"),r);
  CHECK(r.wasOk()); CHECK(v.size()==3);
  if(v.size()==3){ CHECK(v[0].audio.getNumSamples()==n); int bad=0; for(int i=0;i<n;++i) if(std::abs(v[0].audio.getSample(0,i)*32768-x[i])>0.5) ++bad; CHECK(bad==0);
   CHECK(v[0].name=="Cello C3"); CHECK(v[0].rootNote==48); CHECK(v[0].fineTuneCents==50); CHECK(v[0].loopType==1); CHECK(v[0].loopStart==500&&v[0].loopEnd==1499);
   CHECK(v[1].audio.getNumChannels()==2); CHECK(v[1].audio.getNumSamples()==m); int bad2=0; for(int i=0;i<m;++i){ if(std::abs(v[1].audio.getSample(0,i)*8388608-l[i])>0.5||std::abs(v[1].audio.getSample(1,i)*8388608-rr[i])>0.5) ++bad2;} CHECK(bad2==0);
   CHECK(v[2].audio.getNumSamples()==100); CHECK(std::abs(v[2].audio.getSample(1,7)*32768+700)<0.5); }
 }
 // ---------- SFZ
 {
  auto sub=dir.getChildFile("samples"); sub.createDirectory();
  juce::WavAudioFormat wav;
  for(auto nm: {"piano a.wav","piano b.wav"}){ juce::AudioBuffer<float> b(1,400); for(int i=0;i<400;++i) b.setSample(0,i,sine(i,40)); std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(sub.getChildFile(nm)); auto wr=wav.createWriterFor(os, juce::AudioFormatWriterOptions{}.withSampleRate(44100).withNumChannels(1).withBitsPerSample(16)); wr->writeFromAudioSampleBuffer(b,0,400); }
  dir.getChildFile("t.sfz").replaceWithText("// test\n#define $DIR samples\n<control> default_path=$DIR/\n<global> loop_mode=loop_continuous\n<group> tune=5\n<region> sample=piano a.wav pitch_keycenter=c4 loop_start=10 loop_end=99 lokey=0 hikey=60\n<region> sample=piano b.wav key=f#3 loop_mode=no_loop /* block\n comment */\n<region> sample=piano a.wav key=70\n<region> sample=*sine\n");
  juce::Result r=juce::Result::ok(); auto v=readAll(dir.getChildFile("t.sfz"),r);
  CHECK(r.wasOk()); CHECK(v.size()==2);
  if(v.size()==2){ CHECK(v[0].name=="piano a"); CHECK(v[0].rootNote==60); CHECK(v[0].loopStart==10&&v[0].loopEnd==99); CHECK(v[0].fineTuneCents==-5); CHECK(v[1].rootNote==54); CHECK(v[1].loopStart==-1);} 
  CHECK(parseSfzNote("c4")==60); CHECK(parseSfzNote("C#-1")==1); CHECK(parseSfzNote("bb3")==58); CHECK(parseSfzNote("x")==-1);
 }
 // ---------- Akai S1000 image
 {
  const int B=0x2000; juce::MemoryBlock img(B*8, true); auto* p=(juce::uint8*)img.getData();
  auto put16=[&](int o,int v){p[o]=(juce::uint8)v;p[o+1]=(juce::uint8)(v>>8);}; auto put32=[&](int o,int v){put16(o,v);put16(o+2,v>>16);};
  auto akaiName=[&](int o,const char* t){ for(int i=0;i<12;++i){ char c=i<(int)strlen(t)?t[i]:' '; int v= c==' '?10 : (c>='0'&&c<='9')? c-'0' : (c>='A'&&c<='Z')? c-'A'+11 : 10; p[o+i]=(juce::uint8)v; } };
  put16(0,0x0100); // partition size: 256 blocks
  akaiName(0xCA,"VOL1"); put16(0xCA+12,1); put16(0xCA+14,2);
  int fe=2*B; akaiName(fe,"STRINGS"); p[fe+16]='s'; put16(fe+20,3);
  int sh=3*B; p[sh]=3; p[sh+1]=1; p[sh+2]=62; akaiName(sh+3,"STRINGS D4"); p[sh+16]=1; p[sh+17]=0; p[sh+19]=0; p[sh+20]=(juce::uint8)(-20); p[sh+21]=0;
  const int ns=1000; put32(sh+26,ns); put32(sh+38,900); put32(sh+38+6,400); put16(sh+138,0); // rate 0 -> index 1 -> 44100
  for(int i=0;i<ns;++i) put16(sh+150+i*2,(int)(sine(i,64)*20000));
  save(dir.getChildFile("t.img"), img);
  juce::Result r=juce::Result::ok(); auto v=readAll(dir.getChildFile("t.img"),r);
  CHECK(r.wasOk()); CHECK(v.size()==1);
  if(v.size()==1){ CHECK(v[0].name=="A VOL1 STRINGS D4"); CHECK(v[0].rootNote==62); CHECK(v[0].fineTuneCents==20); CHECK(v[0].sampleRate==44100); CHECK(v[0].loopStart==500&&v[0].loopEnd==900); CHECK(std::abs(v[0].audio.getSample(0,30)*32768-(int)(sine(30,64)*20000))<0.5);} 
 }
 // ---------- WAV writing round trip
 {
  ExtractedSample s; s.audio.setSize(1,1000); for(int i=0;i<1000;++i) s.audio.setSample(0,i,sine(i,100)); s.sampleRate=44100; s.rootNote=60; s.fineTuneCents=-25; s.loopStart=100; s.loopEnd=899;
  auto f=dir.getChildFile("out.wav"); CHECK(writeSampleAsWav(s,f).wasOk());
  juce::WavAudioFormat wav; std::unique_ptr<juce::AudioFormatReader> rd(wav.createReaderFor(new juce::FileInputStream(f),true));
  CHECK(rd!=nullptr); if(rd){ auto& m=rd->metadataValues; CHECK(m["MidiUnityNote"].getIntValue()==59); CHECK(m["NumSampleLoops"].getIntValue()==1); CHECK(m["Loop0Start"].getIntValue()==100); CHECK(m["Loop0End"].getIntValue()==899); }
 }

 dir.deleteRecursively();

        beginTest("Bitwig, Ableton and E-mu samples, loops and root notes");
        {
            auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SampleWorksInstrumentReaderTests2").getNonexistentSibling(); dir.createDirectory();
            juce::Result r=juce::Result::ok();
            // Bitwig: zip with multisample.xml and a WAV
            {
                writeWav(dir.getChildFile("tmp.wav"),800,40);
                juce::ZipFile::Builder zb;
                zb.addFile(dir.getChildFile("tmp.wav"),9,"Strings C4.wav");
                auto xml=dir.getChildFile("multisample.xml"); xml.replaceWithText("<?xml version=\"1.0\"?><multisample name=\"Strings\"><layer name=\"L\"><sample file=\"Strings C4.wav\"><key root=\"60\" tune=\"-0.25\"/><loop mode=\"ping-pong\" start=\"100\" stop=\"700\"/></sample></layer></multisample>");
                zb.addFile(xml,9,"multisample.xml");
                { juce::FileOutputStream os(dir.getChildFile("t.multisample")); zb.writeToStream(os,nullptr); }
                auto v=readAll(dir.getChildFile("t.multisample"),r);
                CHECK(r.wasOk()); CHECK(v.size()==1);
                if(v.size()==1){ CHECK(v[0].name=="Strings C4"); CHECK(v[0].rootNote==60); CHECK(v[0].fineTuneCents==25); CHECK(v[0].loopType==1); CHECK(v[0].loopStart==100&&v[0].loopEnd==700); CHECK(v[0].audio.getNumSamples()==800); }
            }
            // Ableton: gzip XML with a MultiSamplePart whose sample is next to the preset
            {
                auto sub=dir.getChildFile("Samples"); sub.createDirectory(); writeWav(sub.getChildFile("Bass.wav"),600,60);
                const juce::String xml="<?xml version=\"1.0\" encoding=\"UTF-8\"?><Ableton><MultiSampler><Player><MultiSampleMap><SampleParts>"
                    "<MultiSamplePart Id=\"0\"><Name Value=\"Bass\"/><RootKey Value=\"36\"/><Detune Value=\"12\"/>"
                    "<SustainLoop><Start Value=\"50\"/><End Value=\"500\"/><Mode Value=\"1\"/></SustainLoop>"
                    "<SampleRef><FileRef><RelativePathType Value=\"1\"/><RelativePath Value=\"Samples/Bass.wav\"/><Path Value=\"/nowhere/Bass.wav\"/></FileRef></SampleRef></MultiSamplePart>"
                    "</SampleParts></MultiSampleMap></Player></MultiSampler></Ableton>";
                juce::MemoryOutputStream gz; { juce::GZIPCompressorOutputStream z(gz,6,juce::GZIPCompressorOutputStream::windowBitsGZIP); z << xml; }
                dir.getChildFile("t.adv").replaceWithData(gz.getData(),gz.getDataSize());
                auto v=readAll(dir.getChildFile("t.adv"),r);
                CHECK(r.wasOk()); CHECK(v.size()==1);
                if(v.size()==1){ CHECK(v[0].name=="Bass"); CHECK(v[0].rootNote==36); CHECK(v[0].fineTuneCents==-12); CHECK(v[0].loopType==0); CHECK(v[0].loopStart==50&&v[0].loopEnd==500); }
            }
            // Emulator IV bank, also inside an EMU3 disk image
            {
                const int frames=400; auto bank=makeE4Bank(frames);
                dir.getChildFile("t.e4b").replaceWithData(bank.getData(),bank.getSize());
                auto v=readAll(dir.getChildFile("t.e4b"),r);
                CHECK(r.wasOk()); CHECK(v.size()==1);
                if(v.size()==1){ CHECK(v[0].name=="Piano_C3"); CHECK(v[0].rootNote==60); CHECK(v[0].sampleRate==22050); CHECK(v[0].fineTuneCents==-50); CHECK(v[0].loopStart==100&&v[0].loopEnd==299); CHECK(std::abs(v[0].audio.getSample(0,7)*32768-(int)(sine(7,50)*30000))<0.5); }

                const int B=512; const int dataStart=5, blocksPerCluster=128; // cluster 64 KB
                juce::MemoryBlock img((size_t)(dataStart+blocksPerCluster)*B,true);
                putText(img,0,"EMU3"); putLE32(img,0x08,2); putLE32(img,0x0C,1); putLE32(img,0x18,3); putLE32(img,0x1C,1); putLE32(img,0x20,dataStart); ((juce::uint8*)img.getData())[0x28]=1;
                putText(img,2*B,"Folder"); ((juce::uint8*)img.getData())[2*B+17]=0x40; putLE16(img,2*B+18,4); for(int k=1;k<7;++k) putLE16(img,(size_t)2*B+18+k*2,0xFFFF);
                putLE16(img,3*B+2,0x7FFF);
                const int lastBlocks=(int)((bank.getSize()+B-1)/B); putText(img,4*B,"MY BANK"); putLE16(img,4*B+18,1); putLE16(img,4*B+20,1); putLE16(img,4*B+22,lastBlocks); putLE16(img,4*B+24,(int)(bank.getSize()-(size_t)(lastBlocks-1)*B)); ((juce::uint8*)img.getData())[4*B+26]=0x81;
                std::memcpy((char*)img.getData()+(size_t)dataStart*B,bank.getData(),bank.getSize());
                dir.getChildFile("t.img").replaceWithData(img.getData(),img.getSize());
                auto w=readAll(dir.getChildFile("t.img"),r);
                CHECK(r.wasOk()); CHECK(w.size()==1);
                if(w.size()==1){ CHECK(w[0].name=="MY BANK Piano_C3"); CHECK(w[0].audio.getNumSamples()==frames); }
            }
            // Emulator III bank: one stereo sample with a forward loop
            {
                const int frames=500; const size_t A=0x800; juce::MemoryBlock b(A+92+(size_t)frames*4,true);
                putText(b,0,"EMULATOR THREE "); putLE32(b,0x6C+100*4,0x1A6FE); putLE32(b,0x204,(juce::uint32)(A-0x74B+0x400000));
                putText(b,A,"Choir Ah"); putLE16(b,A+0x3A,0x61);
                const juce::uint32 sl=92, sr=92+(juce::uint32)frames*2; putLE32(b,A+0x14,sl); putLE32(b,A+0x1C,sl+(frames-1)*2); putLE32(b,A+0x18,sr); putLE32(b,A+0x20,sr+(frames-1)*2);
                putLE32(b,A+0x24,sl+100*2); putLE32(b,A+0x2C,sl+300*2); putLE32(b,A+0x34,31250);
                for(int i=0;i<frames;++i){ putLE16(b,A+sl+(size_t)i*2,(int)(sine(i,25)*10000)); putLE16(b,A+sr+(size_t)i*2,-(int)(sine(i,25)*10000)); }
                dir.getChildFile("t.e3b").replaceWithData(b.getData(),b.getSize());
                auto v=readAll(dir.getChildFile("t.e3b"),r);
                CHECK(r.wasOk()); CHECK(v.size()==1);
                if(v.size()==1){ CHECK(v[0].name=="Choir Ah"); CHECK(v[0].audio.getNumChannels()==2); CHECK(v[0].audio.getNumSamples()==frames); CHECK(v[0].sampleRate==31250); CHECK(v[0].loopStart==100&&v[0].loopEnd==300);
                    CHECK(std::abs(v[0].audio.getSample(1,9)*32768+(int)(sine(9,25)*10000))<0.5); }
            }
            // Emulator X: a bank whose sample is in SamplePool/<bank>SL001.ebl
            {
                auto pool=dir.getChildFile("SamplePool"); pool.createDirectory();
                auto ebl=makeEbl("Organ",300,20,250); pool.getChildFile("MyBankSL001.ebl").replaceWithData(ebl.getData(),ebl.getSize());
                juce::MemoryBlock exb(20+78+10+4,true);
                putText(exb,0,"FORM"); putBE32(exb,4,(juce::uint32)exb.getSize()-8); putText(exb,8,"E5B0"); putText(exb,12,"TOC2"); putBE32(exb,16,78);
                putText(exb,20,"E5SL"); putBE32(exb,24,4); putBE32(exb,28,98); putBE16(exb,32,1); putText(exb,98,"E5SL");
                dir.getChildFile("MyBank.exb").replaceWithData(exb.getData(),exb.getSize());
                auto v=readAll(dir.getChildFile("MyBank.exb"),r);
                CHECK(r.wasOk()); CHECK(v.size()==1);
                if(v.size()==1){ CHECK(v[0].name=="Organ"); CHECK(v[0].sampleRate==48000); CHECK(v[0].audio.getNumSamples()==300); CHECK(v[0].loopStart==20&&v[0].loopEnd==250); }
                auto w=readAll(pool.getChildFile("MyBankSL001.ebl"),r);
                CHECK(r.wasOk()); CHECK(w.size()==1);
            }
            // Akai S5000 program (.akp) naming a WAV next to it, and a multi (.akm) using it
            {
                writeWav(dir.getChildFile("Pad  C3.wav"),500,50,60);   // two spaces, like many libraries
                auto le32b=[](juce::MemoryOutputStream& o, juce::uint32 v){ o.writeInt((int)v); };
                juce::MemoryOutputStream kgrp;
                kgrp.write("kloc",4); le32b(kgrp,16); { juce::uint8 k[16]={}; k[4]=48; k[5]=72; kgrp.write(k,16); }
                kgrp.write("zone",4); le32b(kgrp,48); { juce::uint8 z[48]={}; const char* nm="Pad C3"; z[1]=(juce::uint8)strlen(nm); std::memcpy(z+2,nm,strlen(nm)); z[0x24]=(juce::uint8)(juce::int8)-10; z[0x25]=2; z[0x28]=1; kgrp.write(z,48); }
                kgrp.write("zone",4); le32b(kgrp,48); { juce::uint8 z[48]={}; kgrp.write(z,48); }   // unused
                juce::MemoryOutputStream akp; akp.write("RIFF",4); le32b(akp,0); akp.write("APRG",4);
                akp.write("prg ",4); le32b(akp,6); { juce::uint8 p6[6]={0,0,1,0,0,0}; akp.write(p6,6); }
                akp.write("kgrp",4); le32b(akp,(juce::uint32)kgrp.getDataSize()); akp.write(kgrp.getData(),kgrp.getDataSize());
                dir.getChildFile("PAD.AKP").replaceWithData(akp.getData(),akp.getDataSize());
                auto v=readAll(dir.getChildFile("PAD.AKP"),r);
                CHECK(r.wasOk()); CHECK(v.size()==1);
                if(v.size()==1){ CHECK(v[0].name=="Pad  C3"); CHECK(v[0].rootNote==58); CHECK(v[0].fineTuneCents==10); CHECK(v[0].loopStart==-1); CHECK(v[0].audio.getNumSamples()==500); }

                // The root key an Akai sampler stores in the WAV's smpl sampler data wins:
                // note 65 minus a 'semitone' byte of 1 = 64, then the zone tuning (+1.9) moves it to 62
                {
                    auto wavFile=dir.getChildFile("Pad  C3.wav"); writeWav(wavFile,500,50);
                    juce::MemoryBlock w; wavFile.loadFileAsData(w);
                    juce::MemoryOutputStream smpl; smpl.write("smpl",4); smpl.writeInt(36+18);
                    smpl.writeInt(0x01000047); for(int k=0;k<6;++k) smpl.writeInt(0); smpl.writeInt(0); smpl.writeInt(18);
                    juce::uint8 sd[18]={}; sd[2]=65; sd[3]=1; smpl.write(sd,18);
                    w.append(smpl.getData(),smpl.getDataSize()); putLE32(w,4,(juce::uint32)w.getSize()-8);
                    wavFile.replaceWithData(w.getData(),w.getSize());
                    auto v2=readAll(dir.getChildFile("PAD.AKP"),r);
                    CHECK(v2.size()==1); if(v2.size()==1) { CHECK(v2[0].rootNote==62); }
                }

                juce::MemoryOutputStream akm; akm.write("RIFF",4); le32b(akm,0); akm.write("AMUL",4);
                for(int part=0; part<2; ++part){ akm.write("part",4); le32b(akm,0x30); juce::uint8 pd[0x30]={}; if(part==0){ pd[1]=3; std::memcpy(pd+2,"PAD",3);} akm.write(pd,0x30); }
                dir.getChildFile("multi.akm").replaceWithData(akm.getData(),akm.getDataSize());
                auto w=readAll(dir.getChildFile("multi.akm"),r);
                CHECK(r.wasOk()); CHECK(w.size()==1);
            }
            dir.deleteRecursively();
        }

        beginTest("Zone mapping is read, and SFZ / Bitwig instruments are saved and read back");
        {
            using namespace sampleworks::instrument;
            auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SampleWorksInstrumentWriterTests").getNonexistentSibling(); dir.createDirectory();
            juce::Result r=juce::Result::ok();
            writeWav(dir.getChildFile("soft.wav"),600,40,60);
            writeWav(dir.getChildFile("loud.wav"),600,20,60);
            writeWav(dir.getChildFile("rr2.wav"),600,30,60);

            // An SFZ with velocity layers, a round robin pair and a transposed region
            dir.getChildFile("layers.sfz").replaceWithText(
                "<group> group_label=Piano\n"
                "<region> sample=soft.wav lokey=48 hikey=59 lovel=1 hivel=63 pitch_keycenter=c3 volume=-3 pan=-50\n"
                "<region> sample=loud.wav lokey=48 hikey=59 lovel=64 hivel=127 pitch_keycenter=c3 seq_length=2 seq_position=1\n"
                "<region> sample=rr2.wav lokey=48 hikey=59 lovel=64 hivel=127 pitch_keycenter=c3 seq_length=2 seq_position=2\n"
                "<region> sample=soft.wav lokey=60 hikey=72 pitch_keycenter=c3 transpose=12 tune=5\n");
            auto v=readAll(dir.getChildFile("layers.sfz"),r);
            CHECK(r.wasOk()); CHECK(v.size()==3);
            if(v.size()==3)
            {
                CHECK(v[0].zones.size()==2);   // soft.wav is used by two regions
                if(v[0].zones.size()==2){ CHECK(v[0].zones[0].keyLow==48 && v[0].zones[0].keyHigh==59); CHECK(v[0].zones[0].velHigh==63); CHECK(std::abs(v[0].zones[0].volumeDb+3)<0.01); CHECK(std::abs(v[0].zones[0].pan+0.5)<0.01); CHECK(v[0].zones[0].group=="Piano");
                    CHECK(v[0].zones[1].tuneCents==1205); CHECK(v[0].zones[1].keyLow==60); }
                CHECK(v[1].zones.size()==1); if(!v[1].zones.empty()){ CHECK(v[1].zones[0].velLow==64); CHECK(v[1].zones[0].roundRobin==1); }
                CHECK(v[2].zones.size()==1); if(!v[2].zones.empty()) CHECK(v[2].zones[0].roundRobin==2);
            }

            // One long recording with a note per part (offset=/end=): each part is its own sample
            dir.getChildFile("slices.sfz").replaceWithText(
                "<region> sample=soft.wav offset=0 end=199 key=c1 loop_start=50 loop_end=149\n"
                "<region> sample=soft.wav offset=200 end=399 key=d1\n"
                "<region> sample=soft.wav offset=400 end=599 lokey=40 hikey=42 pitch_keycenter=e1\n"
                "<region> sample=soft.wav offset=400 end=599 lokey=43 hikey=44 pitch_keycenter=e1\n"
                "<region> sample=loud.wav key=60\n");
            {
                juce::Result rs=juce::Result::ok(); auto vs=readAll(dir.getChildFile("slices.sfz"),rs);
                CHECK(rs.wasOk()); CHECK(vs.size()==4);
                if(vs.size()==4)
                {
                    CHECK(vs[0].audio.getNumSamples()==200); CHECK(vs[0].name=="soft C0"); CHECK(vs[0].loopStart==50 && vs[0].loopEnd==149);
                    CHECK(vs[1].name=="soft D0"); CHECK(vs[2].name=="soft E0"); CHECK(vs[2].zones.size()==2);
                    // The parts are the right stretches of the recording
                    juce::WavAudioFormat wf; std::unique_ptr<juce::AudioFormatReader> rd(wf.createReaderFor(new juce::FileInputStream(dir.getChildFile("soft.wav")), true));
                    juce::AudioBuffer<float> whole(1,600); rd->read(&whole,0,600,0,true,true);
                    CHECK(vs[1].audio.getNumSamples()==200 && std::abs(vs[1].audio.getSample(0,17)-whole.getSample(0,217))<1e-6f);
                    CHECK(vs[3].name=="loud" && vs[3].audio.getNumSamples()==600);
                }
            }

            // A model saved as SFZ and as Bitwig reads back with the same zones
            Instrument inst; inst.name="Test Piano";
            auto zone=[&](const char* f,int kl,int kh,int vl,int vh,int root,int tune,double vol,double pan,int rr,const char* grp,int ls,int le){ Zone z; z.sample=dir.getChildFile(f); z.name=juce::File(z.sample).getFileNameWithoutExtension(); z.keyLow=kl; z.keyHigh=kh; z.velLow=vl; z.velHigh=vh; z.root=root; z.tuneCents=tune; z.volumeDb=vol; z.pan=pan; z.roundRobin=rr; z.group=grp; z.loopStart=ls; z.loopEnd=le; return z; };
            inst.zones.push_back(zone("soft.wav",36,59,1,80,48,-30,-2.0,0.25,0,"Soft",100,500));
            inst.zones.push_back(zone("loud.wav",36,59,81,127,48,0,0.0,0.0,1,"Loud",-1,-1));
            inst.zones.push_back(zone("rr2.wav",36,59,81,127,48,0,0.0,0.0,2,"Loud",-1,-1));
            inst.zones.push_back(zone("soft.wav",60,96,1,127,72,1250,-6.0,-0.5,0,"Soft",100,500));
            // What each format keeps: pan, round robin, group names; volume/pan resolution
            struct Keeps { const char* ext; bool pan, rr, group; double volTol, panTol; int pitchTol = 1; };
            const Keeps formats[] = { { "sfz", true, true, true, 0.01, 0.01 }, { "multisample", false, true, true, 0.01, 0 },
                                      { "sf2", true, false, true, 0.1, 0.01 }, { "dls", false, false, true, 0.01, 0 },
                                      { "akp", true, false, false, 0.07, 0.021 }, { "adv", true, false, false, 0.01, 0.01 },
                                      { "dspreset", true, true, true, 0.01, 0.01 },
                                      // TAL: the fine tuning is the layer's (its first zone's)
                                      { "talsmpl", true, false, false, 0.01, 0.01, 51 },
                                      { "zbp", true, true, false, 0.5, 0.01 },
                                      // blackbox: no volume and pan per zone
                                      { "blackbox", false, false, false, 100.0, 0 },
                                      { "xrni", true, true, false, 0.01, 0.01, 1 },
                                      { "zmap", false, false, false, 0.01, 0 } };
            for (auto& fk : formats)
            {
                const juce::String ext(fk.ext);
                auto f=dir.getChildFile("saved "+ext).getChildFile("Test Piano."+formatExtension(ext)); f.getParentDirectory().createDirectory();
                auto saved=saveInstrument(inst,f,ext);
                CHECK(saved.wasOk()); if(saved.failed()) logMessage(ext+": "+saved.getErrorMessage());
                if (ext == "blackbox")
                    f = f.getSiblingFile("Test Piano").getChildFile("preset.xml");
                auto back=readAll(f,r);
                CHECK(r.wasOk()); if(r.failed()) logMessage(ext+": "+r.getErrorMessage());
                size_t count=0; for(auto& smp: back) count+=smp.zones.size();
                CHECK(count==4); if(count!=4) logMessage(ext+": zones "+juce::String((int)count));
                int matched=0;
                for(auto& want: inst.zones)
                {
                    bool found=false;
                    for(size_t i=0;i<back.size() && !found;++i) for(auto& z: back[i].zones)
                    {
                        const int root = z.root<0 ? back[i].rootNote : z.root;
                        const int tune = z.tuneCents - back[i].fineTuneCents;
                        // The same pitch at the root key: some formats move the root by whole semitones
                        const bool samePitch = std::abs((root*100 - tune) - (want.root*100 - want.tuneCents)) <= fk.pitchTol;
                        if(z.keyLow==want.keyLow && z.keyHigh==want.keyHigh && z.velLow==want.velLow && z.velHigh==want.velHigh && samePitch
                           && std::abs(z.volumeDb-want.volumeDb)<=fk.volTol
                           && (!fk.pan || std::abs(z.pan-want.pan)<=fk.panTol)
                           && (!fk.rr || z.roundRobin==want.roundRobin)
                           && (!fk.group || z.group==want.group)) { found=true; break; }
                    }
                    if(found) ++matched;
                }
                CHECK(matched==4);
                if(matched!=4) logMessage(ext+": matched "+juce::String(matched));
                bool loopOk=false;
                for(auto& smp: back) if(smp.loopStart==100 && smp.loopEnd==500) loopOk=true;
                CHECK(loopOk); if(!loopOk) logMessage(ext+": loop lost");
            }
            // DirectWave (program and bank): no round robin, so the second of the pair is left out
            for (auto ext : { juce::String("dwp"), juce::String("dwb") })
            {
                auto f=dir.getChildFile("saved "+ext).getChildFile("Test Piano."+ext); f.getParentDirectory().createDirectory();
                auto saved=saveInstrument(inst,f,ext); CHECK(saved.wasOk()); if(saved.failed()) logMessage(ext+": "+saved.getErrorMessage());
                auto back=readAll(f,r); CHECK(r.wasOk()); if(r.failed()) logMessage(ext+": "+r.getErrorMessage());
                size_t count=0; for(auto& smp: back) count+=smp.zones.size();
                CHECK(count==3); if(count!=3) logMessage(ext+": zones "+juce::String((int)count));
                int matched=0;
                for(auto& want: inst.zones)
                {
                    if (want.roundRobin > 1) continue;
                    for(size_t i=0;i<back.size();++i) for(auto& z: back[i].zones)
                        if(z.keyLow==want.keyLow && z.keyHigh==want.keyHigh && z.velLow==want.velLow && z.velHigh==want.velHigh
                           && std::abs((z.root*100 - z.tuneCents) - (want.root*100 - want.tuneCents)) <= 1
                           && std::abs(z.volumeDb-juce::jmin(0.0,want.volumeDb))<=0.01 && std::abs(z.pan-want.pan)<=0.01) { ++matched; goto next; }
                    next:;
                }
                CHECK(matched==3); if(matched!=3) logMessage(ext+": matched "+juce::String(matched));
                // The embedded audio is padded to blocks of 512 frames (silence after the sample)
                bool loopOk=false; for(auto& smp: back) if(smp.loopStart==100 && smp.loopEnd==500 && smp.audio.getNumSamples()==1024) loopOk=true;
                CHECK(loopOk); if(!loopOk) for(auto& smp: back) logMessage(ext+": loop "+juce::String(smp.loopStart)+"-"+juce::String(smp.loopEnd)+" length "+juce::String(smp.audio.getNumSamples()));
            }

            // Deluge: one layer of key ranges
            {
                Instrument d; d.name="Deluge Test";
                d.zones.push_back(zone("soft.wav",0,59,1,127,48,-30,0.0,0.0,0,"",100,500));
                d.zones.push_back(zone("loud.wav",60,127,1,127,72,0,0.0,0.0,0,"",-1,-1));
                d.zones.push_back(zone("rr2.wav",60,127,1,60,72,0,0.0,0.0,0,"",-1,-1));   // a lower layer: left out
                auto synths=dir.getChildFile("card").getChildFile("SYNTHS"); synths.createDirectory();
                auto f=synths.getChildFile("Deluge Test.xml");
                auto saved=saveInstrument(d,f,"deluge"); CHECK(saved.wasOk()); if(saved.failed()) logMessage(saved.getErrorMessage());
                CHECK(dir.getChildFile("card/SAMPLES/Deluge Test/soft.wav").existsAsFile());
                auto back=readAll(f,r); CHECK(r.wasOk()); if(r.failed()) logMessage("deluge: "+r.getErrorMessage());
                CHECK(back.size()==2);
                if(back.size()==2)
                {
                    CHECK(back[0].zones.size()==1 && back[0].zones[0].keyLow==0 && back[0].zones[0].keyHigh==59);
                    CHECK(back[0].zones[0].root==48 && back[0].zones[0].tuneCents==-30);
                    CHECK(back[0].loopStart==100 && back[0].loopEnd==500);
                    CHECK(back[1].zones.size()==1 && back[1].zones[0].keyLow==60 && back[1].zones[0].keyHigh==127 && back[1].zones[0].root==72);
                }
            }
            // Reason NN-XT keeps everything but the group names
            {
                auto f=dir.getChildFile("saved sxt").getChildFile("Test Piano.sxt"); f.getParentDirectory().createDirectory();
                auto saved=saveInstrument(inst,f,"sxt"); CHECK(saved.wasOk()); if(saved.failed()) logMessage("sxt: "+saved.getErrorMessage());
                auto back=readAll(f,r); CHECK(r.wasOk()); if(r.failed()) logMessage("sxt: "+r.getErrorMessage());
                int matched=0; bool loopOk=false;
                for(auto& want: inst.zones)
                {
                    for(auto& smp: back) for(auto& z: smp.zones)
                        if(z.keyLow==want.keyLow && z.keyHigh==want.keyHigh && z.velLow==want.velLow && z.velHigh==want.velHigh && z.root==want.root
                           && z.tuneCents==want.tuneCents && std::abs(z.volumeDb-want.volumeDb)<0.05 && std::abs(z.pan-want.pan)<0.002 && z.roundRobin==want.roundRobin) { ++matched; goto sxtNext; }
                    sxtNext:;
                }
                for(auto& smp: back) if(smp.loopStart==100 && smp.loopEnd==500) loopOk=true;
                CHECK(matched==4); if(matched!=4) logMessage("sxt: matched "+juce::String(matched));
                CHECK(loopOk);
            }

            // The binary formats which store their samples resampled
            auto pitchOf=[](const sampleworks::instruments::ExtractedSample& s, const sampleworks::instruments::ZoneMapping& z){ return (z.root<0 ? s.rootNote : z.root)*100 - (z.tuneCents - s.fineTuneCents); };
            const double at48 = 48000.0/44100.0;

            // Polyend: one sample, its root as tuning from C
            {
                Instrument p; p.name="Poly";
                p.zones.push_back(zone("soft.wav",0,127,1,127,48,-30,-6.0,0.5,0,"",100,500));
                auto f=dir.getChildFile("Poly.pti");
                CHECK(saveInstrument(p,f,"pti").wasOk());
                auto back=readAll(f,r); CHECK(r.wasOk()); if(r.failed()) logMessage("pti: "+r.getErrorMessage());
                CHECK(back.size()==1 && back[0].zones.size()==1);
                if(back.size()==1 && back[0].zones.size()==1)
                {
                    auto& z=back[0].zones[0];
                    CHECK(std::abs(pitchOf(back[0],z) - (48*100+30))<=1);
                    CHECK(std::abs(z.volumeDb+6.0)<0.1); CHECK(std::abs(z.pan-0.5)<0.01);
                    CHECK(std::abs(back[0].loopStart-100)<=1 && std::abs(back[0].loopEnd-500)<=1);
                    if(!(std::abs(back[0].loopStart-100)<=1)) logMessage("pti loop "+juce::String(back[0].loopStart)+"-"+juce::String(back[0].loopEnd));
                }
            }

            // SP-404MK2: a pad per zone (from key 36)
            {
                Instrument p; p.name="Pads";
                p.zones.push_back(zone("soft.wav",36,36,1,127,36,0,0.0,0.0,0,"",-1,-1));
                p.zones.push_back(zone("loud.wav",37,37,1,127,37,20,-6.0,-0.5,0,"",100,500));
                p.zones.push_back(zone("rr2.wav",38,38,1,127,40,0,0.0,0.0,0,"",-1,-1));
                auto f=dir.getChildFile("Pads.bin");
                auto saved=saveInstrument(p,f,"sp404"); CHECK(saved.wasOk()); if(saved.failed()) logMessage("sp404: "+saved.getErrorMessage());
                auto padconf=dir.getChildFile("Pads/PADCONF.BIN"); CHECK(padconf.existsAsFile()); CHECK(dir.getChildFile("Pads/SMPL/BANK1-02.SMP").existsAsFile());
                auto back=readAll(padconf,r); CHECK(r.wasOk()); if(r.failed()) logMessage("sp404: "+r.getErrorMessage());
                CHECK(back.size()==3);
                int matched=0;
                for(auto& want: p.zones) for(auto& smp: back) for(auto& z: smp.zones)
                    if(z.keyLow==want.keyLow && z.keyHigh==want.keyHigh && std::abs(pitchOf(smp,z)-(want.keyLow*100-want.tuneCents-(want.keyLow-want.root)*100))<=1
                       && std::abs(z.volumeDb-want.volumeDb)<0.1 && std::abs(z.pan-want.pan)<0.02) ++matched;
                CHECK(matched==3); if(matched!=3) logMessage("sp404: matched "+juce::String(matched));
                bool loopOk=false; for(auto& smp: back) if(std::abs(smp.loopStart-100*at48)<=2 && std::abs(smp.loopEnd-500*at48)<=2) loopOk=true;
                CHECK(loopOk);
                // One sample on its own
                auto single=readAll(dir.getChildFile("Pads/SMPL/BANK1-01.SMP"),r); CHECK(r.wasOk() && single.size()==1);
            }

            // MC-707/MC-101: one sample per key (a multisample map), or a tone of one sample
            {
                Instrument p; p.name="Groove";
                p.zones.push_back(zone("soft.wav",0,59,1,127,48,0,-6.0,0.0,0,"",100,500));
                p.zones.push_back(zone("loud.wav",60,127,1,127,72,0,0.0,0.0,0,"",-1,-1));
                auto f=dir.getChildFile("Groove.mpj");
                auto saved=saveInstrument(p,f,"mpj"); CHECK(saved.wasOk()); if(saved.failed()) logMessage("mpj: "+saved.getErrorMessage());
                auto back=readAll(f,r); CHECK(r.wasOk()); if(r.failed()) logMessage("mpj: "+r.getErrorMessage());
                int matched=0;
                for(auto& want: p.zones) for(auto& smp: back) for(auto& z: smp.zones)
                    if(z.keyLow==want.keyLow && z.keyHigh==want.keyHigh && pitchOf(smp,z)==want.root*100 && std::abs(z.volumeDb-want.volumeDb)<0.1) ++matched;
                CHECK(matched==2); if(matched!=2) for(auto& smp: back) for(auto& z: smp.zones) logMessage("mpj zone "+juce::String(z.keyLow)+"-"+juce::String(z.keyHigh)+" pitch "+juce::String(pitchOf(smp,z))+" vol "+juce::String(z.volumeDb));
                bool loopOk=false; for(auto& smp: back) if(smp.loopStart==100 && smp.loopEnd==500) loopOk=true;
                CHECK(loopOk);

                Instrument one; one.name="Lead";
                one.zones.push_back(zone("loud.wav",0,127,1,127,60,25,-3.0,0.5,0,"",-1,-1));
                auto f1=dir.getChildFile("Lead.mpj");
                CHECK(saveInstrument(one,f1,"mpj").wasOk());
                auto back1=readAll(f1,r); CHECK(r.wasOk() && back1.size()==1 && back1[0].zones.size()==1);
                if(back1.size()==1 && back1[0].zones.size()==1)
                {
                    auto& z=back1[0].zones[0];
                    CHECK(pitchOf(back1[0],z)==60*100-25); CHECK(std::abs(z.volumeDb+3.0)<0.1); CHECK(std::abs(z.pan-0.5)<0.02);
                }
            }

            // ZEN-Core: key maps, a partial per velocity layer
            {
                Instrument p; p.name="Zen";
                p.zones.push_back(zone("soft.wav",36,59,1,80,48,0,-6.0,0.0,0,"",100,500));
                p.zones.push_back(zone("loud.wav",36,59,81,127,48,0,0.0,0.0,0,"",-1,-1));
                p.zones.push_back(zone("rr2.wav",60,96,1,127,72,0,0.0,0.0,0,"",-1,-1));
                auto f=dir.getChildFile("Zen.svz");
                auto saved=saveInstrument(p,f,"svz"); CHECK(saved.wasOk()); if(saved.failed()) logMessage("svz: "+saved.getErrorMessage());
                auto back=readAll(f,r); CHECK(r.wasOk()); if(r.failed()) logMessage("svz: "+r.getErrorMessage());
                // The layer below 81 has no zone from 60: the third zone sounds in both layers
                int matched=0;
                for(auto& want: p.zones) for(auto& smp: back) for(auto& z: smp.zones)
                    if(z.keyLow==want.keyLow && z.keyHigh==want.keyHigh && (z.velLow==want.velLow || want.keyLow==60) && pitchOf(smp,z)==want.root*100
                       && std::abs(z.volumeDb-want.volumeDb)<0.1) { ++matched; break; }
                CHECK(matched>=3); if(matched<3) for(auto& smp: back) for(auto& z: smp.zones) logMessage("svz zone "+juce::String(z.keyLow)+"-"+juce::String(z.keyHigh)+" vel "+juce::String(z.velLow)+"-"+juce::String(z.velHigh)+" pitch "+juce::String(pitchOf(smp,z)));
                bool loopOk=false; for(auto& smp: back) if(std::abs(smp.loopStart-100*at48)<=2 && std::abs(smp.loopEnd-500*at48)<=2) loopOk=true;
                CHECK(loopOk); if(!loopOk) for(auto& smp: back) logMessage("svz loop "+juce::String(smp.loopStart)+"-"+juce::String(smp.loopEnd));
            }
            if (std::getenv("KEEP_TEST_FILES") == nullptr) dir.deleteRecursively(); else logMessage("kept " + dir.getFullPathName());
        }
#undef CHECK
    }
};

static InstrumentReadersTests instrumentReadersTests;
