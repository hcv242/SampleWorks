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
#undef CHECK
    }
};

static InstrumentReadersTests instrumentReadersTests;
