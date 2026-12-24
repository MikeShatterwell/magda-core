// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../themes/RuinPaint.hpp"
#include "../themes/RuinControls.hpp"
#include <juce_gui_basics/juce_gui_basics.h>

#include "MainWindow.hpp"
#include "RuinChild.hpp"
#include "RuinPrompts.hpp"
#include "core/AppPaths.hpp"
#include "project/ProjectManager.hpp"
#include "project/serialization/ProjectSerializer.hpp"
#include "../themes/StudioIcons.hpp"
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <set>
#include <thread>

namespace magda {
class SamuraiPanel final : public juce::Component, private juce::Timer {
    juce::File root{juce::SystemStats::getEnvironmentVariable("SAMURAI_OST", "P:/MCPMusic/ost")};
    juce::File mailbox{juce::File::getSpecialLocation(juce::File::tempDirectory)
                           .getChildFile("ost-" + juce::Uuid().toString())};
    std::shared_ptr<juce::ChildProcess> player = std::make_shared<juce::ChildProcess>();
    juce::TextEditor notes;
    juce::Slider heat,depthB,depthC;
    using G = studio_icons::Glyph;
    using C = juce::Colour;
    using Str = juce::String;
    static C accent(int i) {
        static constexpr unsigned int palette[]{0xffff945f,0xff77e1c2,0xffa7aeff,0xffffcd74,0xff78caff,0xffff94b9,
                                                0xffb5df7b,0xffd4a2ff,0xff75e4ed,0xffffaf85,0xfff1dc86,0xff93baff};
        return C(palette[juce::jlimit(0,11,i-1)]);
    }
    inline static float widgetScale=1.f;
    static void text(juce::Graphics& g, Str s, int x, int y, int w, int h, float size,
                     C c, bool bold = false, int align = juce::Justification::centredLeft) {
        g.setColour(c);
        g.setFont(juce::Font(juce::FontOptions(juce::jmin(h*.96f,size*(size>20?1.f:widgetScale)), bold ? juce::Font::bold : juce::Font::plain)));
        ruin::drawFittedText(g, s,x,y,w,h,align,1,.65f);
    }
    static void metal(juce::Graphics& g,juce::Rectangle<float> r,C a,C b,float corner=5.f) {
        if (ruin::draw(g, r.toNearestInt(), "metal", {},
                "background:linear-gradient(to bottom," + ruin::colour(a) + "," +
                ruin::colour(b) + ");border-radius:" + Str(corner) + "px"))
            return;
        g.setGradientFill(juce::ColourGradient(a,0,r.getY(),b,0,r.getBottom(),false));
        ruin::fillRoundedRectangle(g, r,corner);
    }
    static void well(juce::Graphics& g,float x,float y,float w,float h) {
        juce::Rectangle<float> r(x,y,w,h);
        metal(g,r,C(0xff0a0b0c),C(0xff60646a),7);
        metal(g,r.reduced(1.4f),C(0xff060c0f),C(0xff121e21),6);
        g.setColour(C(0x10000000));
        for(float i=y+4;i<y+h-3;i+=3)g.drawHorizontalLine(int(i),x+3,x+w-3);
    }
    static void lamp(juce::Graphics& g,float x,float y,C c,bool on) {
        g.setColour(C(0xff070a0c));g.fillEllipse(x-5,y-5,10,10);
        if(on) {
            g.setGradientFill(juce::ColourGradient(c.withAlpha(.55f),x,y,c.withAlpha(0.f),x+12,y,true));
            g.fillEllipse(x-12,y-12,24,24);
        }
        g.setColour(on?c:C(0xff354047));g.fillEllipse(x-3.4f,y-3.4f,6.8f,6.8f);
        g.setColour(on?C(0xccffffff):C(0x44ffffff));g.fillEllipse(x-1.8f,y-2.4f,3,2);
    }
    struct Hardware : ::magda::ruin::Controls {
        void drawComboBox(juce::Graphics& g,int w,int h,bool down,int,int,int,int,juce::ComboBox&) override {
            well(g,0,0,float(w),float(h));
            g.setColour(down?C(0xffffbb6a):C(0xff9badac));
            juce::Path path;path.addTriangle(w-19.f,h*.5f-2,w-9.f,h*.5f-2,w-14.f,h*.5f+3);g.fillPath(path);
        }
        juce::Font getComboBoxFont(juce::ComboBox&) override {return juce::Font(juce::FontOptions(14.f*juce::jmax(1.f,widgetScale),juce::Font::bold));}
        void positionComboBoxText(juce::ComboBox& b,juce::Label& l) override {
            l.setBounds(9,0,b.getWidth()-30,b.getHeight());l.setFont(getComboBoxFont(b));
        }
        void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,float position,float start,float end,juce::Slider&) override {
            if (ruin::dial(g, {x,y,w,h}, position, start, end, C(0xffffb456), C(0xff303744)))
                return;
            float cx=x+w*.5f,cy=y+h*.5f,r=juce::jmin(w,h)*.5f-3.f;
            auto ring=[&](float rad,C top,C bottom,float dy=0.f) {
                g.setGradientFill(juce::ColourGradient(top,cx-5,cy-r,bottom,cx+5,cy+r,false));
                g.fillEllipse(cx-rad,cy-rad+dy,rad*2,rad*2);
            };
            ring(r,C(0xff070808),C(0xff0c1012),2);
            ring(r-2,C(0xff797c7e),C(0xff14161a));
            ring(r-4,C(0xff0c0e10),C(0xff373a3d));
            for(int i=0;i<=28;++i) {
                float a=start+(end-start)*i/28;
                float dx=std::sin(a),dy=-std::cos(a);
                g.setColour(i<=position*28?C(0xffffb456):C(0xff71777b));
                g.drawLine(cx+dx*(r-2),cy+dy*(r-2),cx+dx*(r+2),cy+dy*(r+2),1.45f);
            }
            ring(r-6,C(0xffb4b8b8),C(0xff292c30));
            ring(r-7,C(0xff454b51),C(0xff121519));
            float a=start+position*(end-start);
            g.setColour(C(0xffffc47b));
            g.drawLine(cx+std::sin(a)*5,cy-std::cos(a)*5,cx+std::sin(a)*(r-8),cy-std::cos(a)*(r-8),2.7f);
        }
    } hardware;
    juce::Image face{juce::Image::RGB,1230,682,true,juce::SoftwareImageType()};
    void buildFace() {
        juce::Graphics g(face);
        metal(g,{0,0,1230,682},C(0xff262c33),C(0xff13171f),0);
        juce::Random random(172);
        for(int y=0;y<682;++y) {
            g.setColour(C(0xff080909).withAlpha(random.nextFloat()*.16f));g.drawHorizontalLine(y,0,1230);
            for(int j=0;j<6;++j) {
                int x=random.nextInt(1230);
                g.setColour(C(0xffffffef).withAlpha(random.nextFloat()*.04f));
                g.drawHorizontalLine(y,float(x),float(x+random.nextInt(280)));
            }
        }
        for(int x:{0,1216}){
            metal(g,{float(x),0,14,682},C(0xff81533a),C(0xff40251b),2);
            for(int i=0;i<14;++i) {
                g.setColour(C(0xff160803).withAlpha(random.nextFloat()*.38f));g.drawVerticalLine(x+i,0,682);
            }
            for(int y:{15,666}) {
                g.setColour(C(0xff101112));g.fillEllipse(x+2.f,y-5.f,10,10);
                g.setGradientFill(juce::ColourGradient(C(0xffc1c0b7),0,y-4.f,C(0xff494641),0,y+4.f,false));
                g.fillEllipse(x+3.f,y-4.f,8,8);
                g.setColour(C(0xff292825));g.drawLine(x+5.f,y-2.f,x+9.f,y+2.f,1.4f);
            }
        }
        well(g,22,65,676,131);
        well(g,705,65,229,71);
        metal(g,{948,65,261,565},C(0xff343e48),C(0xff0f1314));
        metal(g,{949,66,259,563},C(0xff202832),C(0xff141a22));
        well(g,22,640,1187,34);

    }

    struct Key final : juce::Button {
        Str caption;
        G glyph;
        std::unique_ptr<juce::Drawable> icon;
        C tint{0xff303744};
        bool lit = false;
        enum Style { normal, tab, primary, quiet, pill };
        Style style=normal;
        int workspace=-1;
        Key* as(Style kind,C colour=C(0xff83e1ca)){
            style=kind;tint=colour;return this;
        }
        Key(Str action, Str label, G symbol) : Button(action), caption(label), glyph(symbol),
                                             icon(symbol == G::count ? nullptr : studio_icons::icon(symbol)) {
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
        }
        void setSymbol(G symbol, Str label) {
            if (symbol != glyph) {
                glyph = symbol;resetIcon();
                icon = studio_icons::icon(symbol);
            }
            caption = label;
        }
        void paintButton(juce::Graphics& g, bool over, bool down) override {
            auto a=getLocalBounds().toFloat().reduced(.7f);
            auto ink=C(0xffced9e2);
            auto active=lit||style==primary;
            auto fill=active?tint:C(0xff303946);
            bool solid=style==primary || (lit && style==normal);

            if(style==tab){
                if(lit||over){
                    g.setColour(tint.withAlpha(lit?.12f:.06f));ruin::fillRoundedRectangle(g, a,6);
                }
                if(lit){g.setColour(tint);ruin::fillRoundedRectangle(g, 10.f,a.getBottom()-2,getWidth()-20.f,2.5f,1);}
                ink=lit?tint:over?C(0xffffffff):C(0xffb7c1cb);
            }else if(isSwitch(getName())){
                if(lit||over||style==pill){
                    g.setColour((lit?tint:C(0xff98afc3)).withAlpha(down?.26f:lit?.19f:over?.14f:.06f));
                    ruin::fillRoundedRectangle(g, a,style==pill?a.getHeight()/2:5);
                }
                ink=lit?tint:over?C(0xffffffff):ink;
            }else{
                metal(g,a,C(0xff0a0e15),C(0xff404b57),7);
                auto cap=a.reduced(1).translated(0,down?1.f:0.f);
                if(over)fill=fill.brighter(.14f);
                if(down)fill=fill.darker(.18f);
                metal(g,cap,fill.brighter(.045f),fill.darker(solid?.10f:.22f),6);
                g.setColour(C(solid?0x65ffffff:0x19ffffff));g.drawRoundedRectangle(cap,6,1);
                ink=solid?C(0xff0b191d):C(0xffedf3f8);
            }
            if(hasKeyboardFocus(true)){
                g.setColour(C(0xfffcdb92));g.drawRoundedRectangle(a.reduced(1),5,1.5f);
            }
            if(down)g.addTransform(juce::AffineTransform::translation(0,1));
            float font=style==primary||style==tab?16.f:14.f;
            int left=0;
            if(isSwitch(getName())){switchGlyph(g,7,(getHeight()-13)*.5f,lit,getName()=="Less"?C(0xffff887e):accent(2));left=34;}else if(icon){
                float sz=(caption.isEmpty()?20.f:16.f)*juce::jmax(1.f,widgetScale);
                if(iconColour!=ink){
                    icon=studio_icons::icon(glyph);
                    icon->replaceColour(juce::Colours::white,ink);
                    iconColour=ink;
                }
                icon->drawWithin(g,{caption.isEmpty()?(getWidth()-sz)*.5f:10.f,(getHeight()-sz)*.5f,sz,sz},juce::RectanglePlacement::centred,1.f);
                left=juce::roundToInt(sz)+13;
            }
            SamuraiPanel::text(g,caption,left,0,getWidth()-left-2,getHeight(),font/juce::jmax(.81f,juce::jmin(widgetScale,1.f)),ink,true,juce::Justification::centred);
        }
        C iconColour{0};
        void resetIcon(){
            iconColour=C(0);
        }
    };
    std::array<float,1600> meters{};
    juce::OwnedArray<Key> keys;
    juce::Label status, focus;
    Key* transport = nullptr;
    Key* developKey=nullptr;
    Key* screenKey=nullptr;
    std::function<void()> toggleScreen,chooseScale,resetScale;
    Key* scaleKey=nullptr;
    Str sectionTarget="Low";
    static constexpr int maxTakes=12;
    int takeCount=3;
    Str labels="ABCDEFGHIJKL";
    int mixFirst()const{return juce::jmax(0,expanded)/3*3;}
    int mixWidth()const{return 912/juce::jlimit(1,3,takeCount-mixFirst());}
    int mixWaveWidth()const{return mixWidth()-79;}
    juce::ComboBox howMany;
    juce::TextEditor direction;
    juce::StringPairArray styleDrafts,creativeDrafts;
    Str genre;
    int complexity=55,growth=55,discovery=35;
    Key* freedom=nullptr;
    juce::var creativeSettings()const{
        auto* data=new juce::DynamicObject();
        data->setProperty("genre",genre);
        data->setProperty("complexity",complexity);
        data->setProperty("growth",growth);
        data->setProperty("discovery",discovery);
        return juce::var(data);
    }
    void loadCreative(juce::var data){
        genre=data["genre"].toString();
        complexity=data.getProperty("complexity",55);
        growth=data.getProperty("growth",55);
        discovery=data.getProperty("discovery",35);
        if(freedom){freedom->caption=genre.isEmpty()?"Arrange":genre.substring(0,13);freedom->repaint();}
    }
    Key* tracks[3]{};
    int expanded=-1;
    juce::ComboBox sourceTake;
    struct Lanes : juce::Component {
        SamuraiPanel& owner;
        explicit Lanes(SamuraiPanel& p) : owner(p) {}
        juce::var model;
        juce::File path;
        juce::Time stamp;
        int top=0,dragging=-1;
        bool lower=false;
        Str letter;
        static constexpr int left=518, width=215;
        static bool dropped(const Str& role,const Str& section){
            if(role=="Band" || role=="Lead")
                return !(section.contains("Build") || section.contains("Mid") || section.contains("High") || section.contains("Outro"));
            if(role=="Vox")return !section.contains("High");
            if(role=="Drums")return section.contains("Explore") || section.contains("Rest");
            return role=="Bass" && section.contains("Explore");
        }
        static juce::Rectangle<int> chip(int line){return {12,43+37*line,68,15};}
        bool roleAt(int i,juce::Point<int> p)const{
            return model["rows"][i]["id"].toString()!="slow" && chip(i-top).expanded(0,1).withWidth(89).contains(p);
        }
        void roleMenu(const juce::var& row){
            juce::PopupMenu menu;
            juce::StringArray choices{"Bed","Drums","Bass","Synth","Band","Lead","Vox","Other","Transition"};
            auto role=row["role"].toString(),pin=row["pin"].toString();
            for(int i=0;i<choices.size();++i)menu.addItem(i+1,choices[i],true,role==choices[i]);
            menu.addSeparator();
            menu.addItem(10,"Keep in every take",true,pin=="keep");
            menu.addItem(11,"This take only",true,pin=="once");
            menu.addItem(12,"Unpinned",true,pin.isEmpty());
            auto safe=juce::Component::SafePointer<Lanes>(this);
            auto target=letter+" "+row["id"].toString()+" ";
            menu.showMenuAsync(juce::PopupMenu::Options(),[safe,choices,target,file=path](int n){
                if(!safe || n<1 || safe->owner.busy || safe->path!=file)return;
                if(n<=choices.size())safe->owner.send("Role "+target+choices[n-1]);
                else safe->owner.send("Pin "+target+(n==10?"Keep":n==11?"Once":"Off"));
            });
        }
        int size() const {return model["rows"].size();}
        void refresh() {
            if (owner.expanded<0 || dragging>=0) return;
            letter=Str::charToString('A'+owner.expanded);
            auto f=owner.root.getChildFile("rounds").getChildFile(owner.round).getChildFile(letter).getChildFile("lanes.json");
            if (f==path && stamp==f.getLastModificationTime()) return;
            if (f!=path) top=0;
            path=f;
            stamp=f.getLastModificationTime();
            model=juce::JSON::parse(f);
            top=juce::jlimit(0,juce::jmax(0,size()-6),top);
            repaint();
        }
        void paint(juce::Graphics& g) override {
            auto tint=accent(owner.expanded+1);
            C muted(0xffa6b4c9), paper(0xfff1f4fc);
            ruin::fillAll(g, C(0xff141a24));
            text(g,"INSTRUMENT",12,0,130,20,11,muted,true);
            text(g,"ISOLATED AUDIO",180,0,146,20,11,muted,true);
            text(g,"HEAT   /   DRAG BOTH ENDS",left,0,220,20,11,muted,true);
            text(g,"LEVEL",815,0,54,20,11,muted,true);
            if (size()>6) text(g,Str(top+1)+"-"+Str(top+6)+" / "+Str(size())+"   Scroll",351,0,153,20,12,tint);
            if (!size()) text(g,"Save in MAGDA and click Refresh audio to render instrument lanes.",12,46,790,30,15,muted);
            for(int i=0;i<6 && i+top<size();++i) {
                auto row=model["rows"][i+top];
                int y=31+37*i;
                int a=row["start"],b=row["full"],heat=int(owner.heat.getValue());
                auto id=row["id"].toString();
                bool slow=id=="slow";
                int num=slow?-2:id.getIntValue();
                bool here=owner.active()==owner.expanded+1;
                bool solo=here && owner.meters[1578]==num;
                float gain=slow ? owner.meters[4] : a==b ? float(heat>=a) : juce::jlimit(0.f,1.f,float(heat-a)/(b-a));
                if(here && owner.meters[1578]!=-1) gain=solo?1.f:0.f;
                else if(here && owner.meters[6]>0) {
                    const juce::StringArray roles{"All","Bed","Drums","Bass","Synth","Band","Lead","Vox","SlowMotion","Other","Transition"};
                    gain=roles[int(owner.meters[6])]==row["role"].toString()?1.f:0.f;
                }
                if(here && owner.meters[1579]>0) gain=slow?0.f:1.f;
                if(bool(row["silent"]))gain=0;
                g.setColour(C(i%2?0xff191f2b:0xff1c2330));
                g.fillRect(0,y-6,912,35);
                text(g,row["name"].toString(),12,slow?y:y-6,bool(row["custom"])?145:159,slow?22:18,13,gain>0?paper:muted,true);
                if(!slow){
                    auto role=row["role"].toString(),pin=row["pin"].toString();
                    bool warn=dropped(role,owner.sectionTarget);
                    auto ink=warn?C(0xffff887e):role=="Other"?accent(4):role=="Transition"?accent(2):C(0xffb3caff);
                    auto box=chip(i);
                    g.setColour(ink.withAlpha(.15f));ruin::fillRoundedRectangle(g, box.toFloat(),4);
                    if(bool(row["roleSet"])){
                        g.setColour(ink.withAlpha(.55f));g.drawRoundedRectangle(box.toFloat().reduced(.5f),4,1);
                    }
                    text(g,role+(warn?" !":""),box.getX()+2,box.getY(),box.getWidth()-4,box.getHeight(),12,ink,true,juce::Justification::centred);
                    float py=float(box.getY());
                    if(pin=="keep"){
                        g.setColour(accent(2));g.drawRoundedRectangle(88.f,py+2,6,8,3,1.5f);
                        ruin::fillRoundedRectangle(g, 86.f,py+6,10,7,1.5f);
                    }else if(pin=="once"){
                        g.setColour(accent(4));g.fillEllipse(84.f,py+.5f,14,14);
                        text(g,"1",84,box.getY(),14,15,12,C(0xff141a24),true,juce::Justification::centred);
                    }
                }
                if(bool(row["custom"]))editMark(g,161.f,y+6.f);
                auto wave=row["peaks"];
                g.setColour(tint.withAlpha(.19f+gain*.77f));
                for(int j=0;j<wave.size();++j) {
                    auto h=juce::jmax(0.55f,float(wave[j])*8.7f);
                    g.fillRect(180.f+j*1.23f,y+11.f-h,1.f,h*2.f);
                }
                if(here && owner.meters[3]>0) {
                    g.setColour(paper);
                    g.drawVerticalLine(180+int(319*owner.meters[2]/owner.meters[3]),float(y+1),float(y+21));
                }
                if (!slow) {
                    int l=left+a*width/100,r=left+b*width/100;
                    g.setColour(C(0xff384354));g.fillRect(left,y+9,width,5);
                    g.setColour(tint.withAlpha(.38f));g.fillRect(r,y+9,left+width-r,5);
                    g.setColour(tint);g.fillRect(l,y+9,r-l,5);
                    for(int x:{l,r})g.fillEllipse(float(x-4),float(y+7),8,8);
                    g.setColour(paper);g.drawVerticalLine(left+heat*width/100,float(y+3),float(y+19));
                } else text(g,"Slow motion switch",left,y,width,22,12,muted);
                text(g,slow?"FX":b==0?"Always":Str(a)+"-"+Str(b)+"%",745,y,69,22,12,muted);
                text(g,gain==0?"Off":Str(juce::roundToInt(gain*100))+"%",815,y,48,22,13,gain>0?tint:muted,true);
                switchGlyph(g,861,y+6,solo,tint,.75f);
                text(g,"Solo",881,y,28,22,11,solo?tint:paper,true,juce::Justification::centred);
            }
        }
        void mouseWheelMove(const juce::MouseEvent&,const juce::MouseWheelDetails& w) override {
            top=juce::jlimit(0,juce::jmax(0,size()-6),top+(w.deltaY<0?1:-1));repaint();
        }
        int value(int x) const {return juce::jlimit(0,100,juce::roundToInt(100.f*(x-left)/width));}
        void mouseDown(const juce::MouseEvent& e) override {
            int i=top+(e.y-25)/37;
            if(e.y<25 || e.y>=247 || i>=size() || owner.busy)return;
            auto row=model["rows"][i];
            if(roleAt(i,e.getPosition())){roleMenu(row);return;}
            if(e.x>=857) {owner.send("Isolate "+letter+" "+row["id"].toString());return;}
            if(e.x<left-6 || e.x>left+width+6 || row["id"].toString()=="slow")return;
            dragging=i;
            int a=row["start"],b=row["full"];
            lower=a!=b ? 2*value(e.x)<a+b : value(e.x)<a;
            mouseDrag(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if(dragging<0)return;
            auto row=model["rows"][dragging];
            int v=value(e.x);
            if(lower)row.getDynamicObject()->setProperty("start",juce::jmin(v,int(row["full"])));
            else row.getDynamicObject()->setProperty("full",juce::jmax(v,int(row["start"])));
            repaint();
        }
        void mouseUp(const juce::MouseEvent&) override {
            if(dragging<0)return;
            auto row=model["rows"][dragging];
            owner.send("Gate "+letter+" "+row["id"].toString()+" "+row["start"].toString()+" "+row["full"].toString());
            dragging=-1;
        }
    } lanes{*this};
    void showMix(int index){
        expanded=juce::jlimit(0,takeCount-1,index);
        sourceTake.setSelectedId(expanded+1,juce::dontSendNotification);
        lanes.refresh();
        for(int k=0;k<3;++k){
            tracks[k]->setVisible(page==1 && mixFirst()+k<takeCount);
            tracks[k]->setTopLeftPosition(31+k*mixWidth(),246);
        }
    }
    Str lastStatus, round;
    juce::ComboBox variation, axis;
    juce::TextEditor variationName;
    juce::StringArray ids;
    juce::Array<bool> deleted;
    Key *generateButton=nullptr, *removeButton=nullptr;
    bool approvedTake[maxTakes]{};
    juce::Image history{juce::Image::RGB,216,64,true,juce::SoftwareImageType()};
    juce::Time modified;
    float lastFrame=-1;
    int count=0, approvedCount=0, poll=0;
    bool busy=false;
    juce::ComboBox roundPicker,partPicker;
    juce::StringArray roundNames,sectionNames;
    Key* treeButton=nullptr;
    static juce::var findEntry(const juce::var& data,const Str& id){
        if(auto* list=data["variations"].getArray())for(auto& v:*list)if(v["id"].toString()==id)return v;
        return {};
    }
    struct Tree : juce::Component {
        SamuraiPanel& panel;
        explicit Tree(SamuraiPanel& p):panel(p){}
        struct Node {
            Str id,title,subtitle,parent;
            int port=0;
            bool saved=false,approved=false,rejected=false;
            float x=0,y=0;
            juce::var waves[maxTakes];
            int ratings[maxTakes]{};
            bool custom[maxTakes]{};
            int count=1;
            int queued=0; // 1-based place of a waiting background render
            bool fresh=false; // a round never opened
            bool root=false; // started for its own section, seeded from another take
            Str section;
            float height()const{return 52.f+38*count;}
            std::vector<int> children;
        };
        std::vector<Node> nodes;
        juce::Point<float> origin{36,100},start;
        float zoom=1,spanX=0,spanY=0;
        Str picked,lastRound,hoverNode;
        int hoverRow=-1,hoverZone=0;
        // The template, one block per section, drawn to scale under the graph.
        struct Block { Str name,family,role; int bars=4,chosen=0,approved=0; bool alt=false; float x=0,w=0; };
        std::vector<Block> blocks;
        int hoverBlock=-1;
        Str hoverSection;
        static constexpr int mapTop=318;
        int currentBlock()const{
            for(int i=0;i<int(blocks.size());++i)if(blocks[i].name==panel.sectionTarget)return i;
            return -1;
        }
        int lengthFor(Str section)const{
            for(auto& b:blocks)if(b.name==section)return b.chosen;
            return 0;
        }
        int blockAt(juce::Point<int> p)const{
            if(p.y<mapTop||p.y>=357)return -1;
            for(int i=0;i<int(blocks.size());++i)if(p.x>=blocks[i].x-1 && p.x<blocks[i].x+blocks[i].w+1)return i;
            return -1;
        }
        void mapTemplate(const juce::var& data){
            blocks.clear();
            int total=0;
            if(auto* list=panel.canon.sections.getArray())for(auto& spec:*list){
                Block b;
                b.name=spec["name"].toString();
                b.role=spec["role"].toString();
                b.bars=juce::jmax(1,int(spec["bars"]));
                b.alt=spec["song"].toString()=="Two";
                b.family=b.name.substring(b.alt?3:0).retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
                if(b.family.length()>3 && (b.family.endsWithChar('B')||b.family.endsWithChar('C')))b.family=b.family.dropLastCharacters(1);
                b.chosen=int(data["barLengths"][juce::Identifier(b.name)]);
                if(auto* saved=data["variations"].getArray())for(auto& v:*saved)
                    b.approved+=bool(v["approved"]) && !bool(v["deleted"]) && v["section"].toString()==b.name;
                total+=b.bars;
                blocks.push_back(b);
            }
            float x=12,scale=(888.f-2*juce::jmax(0,int(blocks.size())-1))/juce::jmax(1,total);
            for(auto& b:blocks){b.x=x;b.w=b.bars*scale;x+=b.w+2;}
            hoverBlock=juce::jmin(hoverBlock,int(blocks.size())-1);
        }
        static C blockColour(const Block& b){
            if(b.role=="Level")return b.family=="High"?C(0xffff7d6b):b.family=="Mid"?C(0xffffbd75):C(0xff7fc4ff);
            if(b.role=="BuildUp")return C(0xffe7e08a);
            if(b.role=="Breakdown")return C(0xffb9a2ff);
            if(b.role=="Explore"||b.role=="Rest")return C(0xff76e3c7);
            return C(0xffa9b8ca);
        }
        C sectionColour(Str name)const{
            for(auto& b:blocks)if(b.name==name)return blockColour(b);
            return C(0xffa9b8ca);
        }
        static Str roleWord(Str role){
            return role=="BuildUp"?Str("BUILD-UP"):role=="Level"?Str("LEVEL"):role.toUpperCase();
        }
        Str roleOf(Str name)const{
            for(auto& b:blocks)if(b.name==name)return b.role;
            return {};
        }
        void startPart(Str section,Str origin){
            if(panel.busy)return;
            panel.observeProject(true);
            panel.send("Start "+section+" "+origin);
        }
        // Every template section, marked by what it already has, as a submenu of new roots.
        juce::PopupMenu partsMenu(int base,Str except={})const{
            juce::PopupMenu parts;
            bool two=false;
            for(int i=0;i<int(blocks.size());++i){
                auto& b=blocks[i];
                if(b.alt && !two){two=true;parts.addSeparator();parts.addSectionHeader("Song Two");}
                int own=b.approved;
                parts.addItem(base+i,b.name+"     /     "+roleWord(b.role).toLowerCase()+(own?"     /     "+Str(own)+" approved":"     /     missing"),b.name!=except);
            }
            return parts;
        }
        Str blockHint(const Block& b)const{
            return b.name+"   /   template "+Str(b.bars)+(b.bars==1?" bar":" bars")+"   /   new takes "+
                   (b.chosen?Str(b.chosen)+(b.chosen==1?" bar":" bars"):Str("keep their source length"))+
                   "   /   "+Str(b.approved)+" approved   /   Click to set";
        }
        void drawMap(juce::Graphics& g){
            g.setColour(C(0xe60b1119));g.fillRect(0,mapTop,getWidth(),357-mapTop);
            g.setColour(C(0xff2b3648));g.drawHorizontalLine(mapTop,0,float(getWidth()));
            int now=currentBlock();
            for(int i=0;i<int(blocks.size());++i){
                auto& b=blocks[i];
                // One label per run of a family: Low and LowB read as a single LOW.
                if(i==0 || blocks[i-1].family!=b.family || blocks[i-1].alt!=b.alt){
                    float end=b.x+b.w;
                    for(int j=i+1;j<int(blocks.size()) && blocks[j].family==b.family && blocks[j].alt==b.alt;++j)end=blocks[j].x+blocks[j].w;
                    bool here=now>=i && now>=0 && blocks[now].x<end;
                    if(end-b.x>=20)text(g,b.family.toUpperCase(),int(b.x)-9,mapTop+3,int(end-b.x)+18,13,10,
                         here?C(0xffedf4ff):b.alt?C(0xff8fa0b6):C(0xffb4c2d3),true,juce::Justification::centred);
                }
                if(b.alt && (i==0 || !blocks[i-1].alt)){g.setColour(C(0xff5d6c80));g.fillRect(b.x-1.5f,mapTop+4.f,1.f,31.f);}
                auto ink=blockColour(b);
                bool on=i==now,hot=i==hoverBlock || (hoverSection.isNotEmpty() && b.name==hoverSection);
                g.setColour(ink.withAlpha(on?1.f:hot?.66f:b.approved?.48f:.26f));
                ruin::fillRoundedRectangle(g, b.x,mapTop+17.f,b.w,17,3);
                if(b.approved && !on){g.setColour(ink);g.fillRect(b.x+2,mapTop+31.5f,b.w-4,1.5f);}
                if(on){g.setColour(C(0xffedf4ff));g.drawRoundedRectangle(b.x-1,mapTop+16.f,b.w+2,19,3.5f,1.4f);}
                int shown=b.chosen?b.chosen:b.bars;
                if(b.w>=11)text(g,Str(shown),int(b.x),mapTop+17,int(b.w),17,10,on?C(0xff101822):b.chosen?C(0xffedf4ff):ink.withAlpha(.8f),b.chosen>0||on,juce::Justification::centred);
            }
        }
        void barsMenu(int index){
            if(index<0||index>=int(blocks.size())||panel.busy)return;
            auto b=blocks[index];
            juce::PopupMenu menu;
            menu.addSectionHeader(b.name+"   /   length of new takes");
            menu.addItem(100,"Keep the source take's length",true,b.chosen==0);
            menu.addSeparator();
            for(int n:{1,2,4,6,8,12,16,24,32})
                menu.addItem(n,Str(n)+(n==1?" bar":" bars")+(n==b.bars?"     /     template":""),true,b.chosen==n);
            menu.addSeparator();
            menu.addSectionHeader(Str(b.approved)+" approved in the Library");
            auto seed=picked.isNotEmpty()?"@"+picked:panel.round+":"+letter();
            menu.addSeparator();
            menu.addItem(300,"Start a new "+b.name+" root from "+(picked.isNotEmpty()?Str("this snapshot"):"R"+panel.round+" "+letter()),!panel.busy);
            auto safe=juce::Component::SafePointer<Tree>(this);
            auto track=panel.trackId;
            auto name=b.name;
            menu.showMenuAsync(juce::PopupMenu::Options(),[safe,track,name,seed](int n){
                if(!safe || n<1)return;
                auto& p=safe->panel;
                if(p.busy || p.trackId!=track)return;
                if(n==300){safe->startPart(name,seed);return;}
                p.send("Bars "+name+" "+Str(n==100?0:n));
            });
        }
        void mouseExit(const juce::MouseEvent&)override{hoverNode.clear();hoverSection.clear();hoverBlock=-1;repaint();}
        void mouseMove(const juce::MouseEvent& e)override{
            hoverNode.clear();hoverSection.clear();
            hoverBlock=blockAt(e.getPosition());
            auto pt=(e.position-origin)/zoom;
            if(e.y>=42 && e.y<mapTop)for(auto& n:placed()){
                float x=pt.x-n.x,y=pt.y-n.y-44;
                if(n.id.isEmpty()||x<10||x>237||y<0||y>=38*n.count)continue;
                hoverNode=n.id;hoverRow=int(y)/38;hoverSection=n.section;
                hoverZone=x>=128 && x<=160?3:x>=199?2:!n.saved && x>160?1:0;
                break;
            }
            setMouseCursor(hoverNode.isNotEmpty()||hoverBlock>=0||e.y<42|| (e.y<385 && e.x>790 && refs.size())?
                juce::MouseCursor::PointingHandCursor:juce::MouseCursor::NormalCursor);
            repaint();
        }
        juce::var advice;
        juce::OwnedArray<Key> actions;
        juce::TextEditor feedback;
        int votes[maxTakes]{};
        bool hasPast=false;
        juce::StringArray refs;
        Str pendingRound,pendingOp;
        int pendingIndex=0;
        Str primary()const{return panel.round+":"+letter();}
        Str referenceSummary()const{
            Str summary="From  R"+panel.round+" "+letter();
            if(picked.isNotEmpty())for(auto& n:nodes)if(n.id==picked)summary="Snapshot  "+n.title.substring(0,24);
            for(auto& ref:refs)if(ref!=primary()||picked.isNotEmpty())summary+="    +    R"+ref.replace(":"," ");
            return summary;
        }
        void pin(Str ref){
            if(refs.contains(ref))refs.removeString(ref);
            else if(refs.size()<4)refs.add(ref);
            else panel.status.setText("Up to four additional references. Unpin one to replace it.",juce::dontSendNotification);
            repaint();
        }
        Str letter()const{return panel.sourceTake.getText();}
        void setup(){
            auto make=[this](Str action,Str caption,G icon,int x,int w){
                auto* b=actions.add(new Key(action,caption,icon));
                b->setBounds(x,384,w,36);
                b->onClick=[this,action]{
                    if(panel.busy)return;
                    auto l=letter();
                    if(action=="Edit"){panel.openTake(l);return;}
                    if(action=="Lanes"){
                        panel.showPage(1);
                        return;
                    }
                    if(action=="Prefer"||action=="Approve")panel.observeProject(true);
                    if(action=="Prefer" && panel.sourceTake.getSelectedItemIndex()>=0 && votes[panel.sourceTake.getSelectedItemIndex()]<0){
                        panel.send("Generate");return;
                    }
                    if(action=="More" || action=="Less"){
                        int i=panel.sourceTake.getSelectedItemIndex();
                        if(i<0)return;
                        bool clear=votes[i]==(action=="More"?1:-1);
                        panel.send("Rate "+l+" "+(clear?Str("Clear"):action));
                    }else if(action=="Revise"){
                        // A note revises the take; only an existing like also records a preference.
                        int i=panel.sourceTake.getSelectedItemIndex();
                        panel.observeProject(true);
                        panel.send(i>=0 && votes[i]>0?"Prefer "+l:Str("Generate"));
                    }else if(action=="Back")panel.send("Back");
                    else if(action=="Branch"){
                        int index=panel.ids.indexOf(picked);
                        if(index<0)return;
                        panel.variation.setSelectedItemIndex(index,juce::dontSendNotification);
                        panel.send("Branch");
                    }
                    else panel.send(action+" "+l);
                };
                addAndMakeVisible(b);
                return b;
            };
            make("More","Like",G::plus,0,109)->as(Key::pill,accent(2));
            make("Less","Dislike",G::minus,0,116)->as(Key::pill,accent(1));
            make("Prefer","Prefer + branch",G::route,0,222)->as(Key::primary);
            make("Lanes","Mix",G::mixer,0,90);
            make("Edit","Edit",G::pen,0,90);
            make("Approve","Approve",G::select,0,112)->as(Key::quiet,accent(2));
            make("Back","Back",G::undo,0,90)->as(Key::quiet);
            make("Branch","Fork snapshot",G::route,0,222)->as(Key::primary);
            make("Revise","Revise",G::pen,0,114)->as(Key::normal,accent(4));
            for(int i:{2,5,7})actions[i]->onStateChange=[this]{repaint();};
            actions[0]->setBounds(12,386,109,36);
            actions[1]->setBounds(127,386,119,36);
            actions[5]->setBounds(783,386,119,36);
            actions[6]->setBounds(12,5,87,31);
            feedback.setBounds(257,386,518,36);
            feedback.setIndents(8,6);
            feedback.setColour(juce::TextEditor::backgroundColourId,C(0xff0b1219));
            feedback.setTextToShowWhenEmpty("Optional note  /  what to keep or change in the next takes",C(0xffa6b5c5));
            feedback.onTextChange=[this]{panel.notes.setText(feedback.getText(),false);update();};
            addAndMakeVisible(feedback);
            update();
        }
        void update(){
            if(actions.size()<9)return;
            auto i=panel.sourceTake.getSelectedItemIndex();
            bool saved=picked.isNotEmpty();
            for(int k=0;k<actions.size();++k){
                auto* b=actions[k];
                bool enabled=!panel.busy && (k==6 || (k==7?saved:!saved && i>=0));
                b->setEnabled(enabled);b->setAlpha(enabled?1.f:.42f);
            }
            actions[0]->setVisible(!saved);actions[1]->setVisible(!saved);
            actions[5]->setVisible(!saved);
            actions[3]->setVisible(false);actions[4]->setVisible(false);
            bool revise=!saved && i>=0 && (votes[i]<0 || feedback.getText().trim().isNotEmpty());
            actions[8]->setVisible(revise);
            actions[8]->setBounds(661,386,114,36);
            feedback.setBounds(257,386,revise?398:518,36);
            actions[8]->caption="Revise "+letter();
            actions[2]->setVisible(isVisible()&&!saved);
            actions[7]->setVisible(isVisible()&&saved);
            auto amount=panel.howMany.getSelectedId();
            auto quantity=Str(amount)+(amount==1?" take":" takes");
            actions[0]->caption="Like "+letter();
            actions[1]->caption="Dislike "+letter();
            actions[2]->caption=panel.busy?"Rendering...":i>=0 && votes[i]<0?"Branch without liking":"Like + branch";
            actions[7]->caption=panel.busy?Str("Rendering..."):"Fork  /  "+quantity;
            actions[5]->caption="Approve "+letter();
            actions[6]->setEnabled(!panel.busy && hasPast);
            actions[6]->setAlpha(actions[6]->isEnabled()?1.f:.4f);
            actions[0]->lit=i>=0 && !saved && votes[i]==1;
            actions[1]->lit=i>=0 && !saved && votes[i]==-1;
            actions[7]->lit=saved;
            repaint();
        }
        void follow(){
            for(auto& n:nodes)if(n.id==panel.round){
                zoom=juce::jlimit(.86f,1.1f,zoom);
                origin={getWidth()*.62f-(n.x+123)*zoom,180-(n.y+(n.count>5?62+38*panel.sourceTake.getSelectedItemIndex():n.height()/2))*zoom};
                break;
            }
            repaint();
        }
        void fit() {
            zoom=juce::jlimit(.18f,1.16f,juce::jmin(854.f/juce::jmax(1.f,spanX),264.f/juce::jmax(1.f,spanY)));
            origin={(getWidth()-spanX*zoom)/2,44+(272-spanY*zoom)/2};
            repaint();
        }
        void scale(float factor,juce::Point<float> at) {
            float z=juce::jlimit(.15f,2.5f,zoom*factor);
            origin=at-(at-origin)*(z/zoom);
            zoom=z; repaint();
        }
        // Rebuilds read only these two fields; lanes.json is mostly `rows` (27 KB of 28 KB measured).
        struct LaneSummary { juce::Time mtime; juce::int64 size=-1; juce::var overview; bool custom=false; };
        std::map<Str,LaneSummary> laneCache;
        const LaneSummary& lanesOf(const juce::File& file,std::set<Str>& seen){
            auto& entry=laneCache[file.getFullPathName()];
            seen.insert(file.getFullPathName());
            auto mtime=file.getLastModificationTime();
            auto size=file.getSize();
            if(mtime!=entry.mtime || size!=entry.size){
                auto lanes=juce::JSON::parse(file);
                entry={mtime,size,lanes["overview"],bool(lanes["custom"])};
            }
            return entry;
        }
        void rebuild(juce::var data) {
            std::set<Str> seen;
            nodes.clear();
            hasPast=data["past"].size()>0;
            bool changed=lastRound!=panel.round;
            if(changed){
                picked.clear();
                if(lastRound.isNotEmpty() && data["history"].size()>0){
                    auto& last=data["history"][data["history"].size()-1];
                    if(pendingRound.isEmpty() && last["result"].toString()==panel.round){
                        panel.sourceTake.setSelectedId(1,juce::dontSendNotification);
                        feedback.clear();panel.notes.clear();refs.clear();
                    }
                }
                lastRound=panel.round;
            }
            for(auto& v:votes)v=0;
            if(auto* events=data["history"].getArray())for(auto& e:*events){
                if(e["round"].toString()!=panel.round||!e.hasProperty("verdict"))continue;
                int j=Str("ABCDEFGHIJKL").indexOf(e["letter"].toString());
                if(j>=0&&j<maxTakes)votes[j]=int(e["verdict"]);
            }
            auto rounds=data["rounds"];
            auto* obj=rounds.getDynamicObject();
            if(!obj)return;
            // Every round the listener has been in has an event: a rating, a take, or the jump away from it.
            std::set<Str> visited{data["current"].toString()};
            if(auto* events=data["history"].getArray())for(auto& e:*events)visited.insert(e["round"].toString());
            for(auto& key:obj->getProperties()) {
                Node n;
                n.id=key.name.toString();
                n.title="R"+n.id;
                n.subtitle=key.value["focus"].toString().toUpperCase();
                if(key.value.hasProperty("section"))n.subtitle=key.value["section"].toString().toUpperCase()+" "+key.value["heat"].toString()+"%";
                n.parent=key.value["parent"].toString();
                n.fresh=!visited.count(n.id);
                if(auto* events=data["history"].getArray())for(auto& e:*events) {
                    if(e["round"].toString()==n.id && e.hasProperty("verdict")){
                        int idx=Str("ABCDEFGHIJKL").indexOf(e["letter"].toString());
                        if(idx>=0 && idx<maxTakes)n.ratings[idx]=int(e["verdict"]);
                    }
                    if(e["round"].toString()==n.id && e["action"].toString()=="Reject all")n.rejected=true;
                    if(e["result"].toString()!=n.id)continue;
                    auto action=e["action"].toString();
                    auto from=findEntry(data,e["variation"].toString());
                    if((action=="Branch" || action.startsWith("Develop ")) && from.isObject() && !bool(from["deleted"]))n.parent=e["variation"].toString();
                    auto letter=action.startsWith("Prefer ") ? action.getLastCharacters(1) : e["source"].toString();
                    n.port=juce::jmax(0,Str("ABCDEFGHIJKL").indexOf(letter));
                }
                // A round whose parent was deleted hangs from that parent's own source.
                auto graft=key.value["graft"];
                if(graft.isObject()){
                    n.parent=key.value["parent"].toString();
                    auto from=findEntry(data,graft["snapshot"].toString());
                    if(from.isObject() && !bool(from["deleted"]))n.parent=from["id"].toString();
                    n.port=juce::jmax(0,Str("ABCDEFGHIJKL").indexOf(graft["port"].toString()));
                }
                if(auto* options=key.value["options"].getDynamicObject())n.count=juce::jlimit(1,maxTakes,options->getProperties().size());
                for(int i=0;i<n.count;++i) {
                    auto f=panel.root.getChildFile("rounds").getChildFile(n.id).getChildFile(Str::charToString('A'+i));
                    auto& lanes=lanesOf(f.getChildFile("lanes.json"),seen);
                    n.waves[i]=lanes.overview;
                    n.custom[i]=lanes.custom;
                }
                auto parent=key.value["parent"].toString();
                n.section=key.value["section"].toString();
                if(bool(key.value["root"])){
                    n.root=true;n.parent.clear();
                    n.title+="   /   from "+parent+Str::charToString('A'+n.port);
                }else if(parent.isNotEmpty())n.title+="   /   "+parent+Str::charToString('A'+n.port);
                nodes.push_back(n);
            }
            if(auto* list=data["variations"].getArray())for(auto& v:*list) {
                if(bool(v["deleted"]))continue;
                Node n;
                n.id=v["id"].toString();
                n.title=v["name"].toString();
                n.saved=true;
                n.approved=bool(v["approved"]);
                n.subtitle=n.approved?"APPROVED":"DRAFT";
                n.parent=v["round"].toString();
                n.port=juce::jmax(0,Str("ABCDEFGHIJKL").indexOf(v["letter"].toString()));
                auto& lanes=lanesOf(panel.root.getChildFile("library").getChildFile(n.id).getChildFile("lanes.json"),seen);
                n.waves[0]=lanes.overview;
                n.custom[0]=lanes.custom;
                nodes.push_back(n);
            }
            for(auto it=laneCache.begin();it!=laneCache.end();)it=seen.count(it->first)?std::next(it):laneCache.erase(it);
            for(int i=refs.size();--i>=0;)if(!obj->hasProperty(refs[i].upToFirstOccurrenceOf(":",false,false)))refs.remove(i);
            mapTemplate(data);
            arrangeNodes(nodes,spanX,spanY);
            if(changed && isVisible()){fit();if(zoom<.68f)follow();}
            update();
            repaint();
        }
        static void arrangeNodes(std::vector<Node>& graph,float& width,float& height) {
            for(auto& n:graph)n.children.clear();
            std::vector<int> roots;
            for(int i=0;i<int(graph.size());++i) {
                bool found=false;
                for(auto& parent:graph) if(parent.id.isNotEmpty() && parent.id==graph[i].parent) {parent.children.push_back(i);found=true;break;}
                if(!found)roots.push_back(i);
            }
            float y=0;
            width=0;
            std::function<void(int,int)> layout=[&](int id,int depth) {
                auto& n=graph[id];
                n.x=depth*328.f;
                width=juce::jmax(width,n.x+247);
                float top=y;
                if(n.children.empty()){n.y=y;y+=n.height()+22;}
                else {
                    for(int child:n.children)layout(child,depth+1);
                    n.y=juce::jmax(top,(graph[n.children.front()].y+graph[n.children.back()].y)/2);
                    y=juce::jmax(y,n.y+n.height()+22);
                }
            };
            for(int i:roots)layout(i,0);
            height=juce::jmax(y-23,167.f);
        }
        // Hover runs the real layout on a copy. Never send a command or move the user's camera.
        bool checkingPreview=false,previewPlaced=false;
        juce::var incoming;
        bool renderingNode() const {
            return incoming.isObject() && incoming["depths"].size()>0 && incoming["depths"].size()<=maxTakes;
        }
        // While takes render in the background the graph stays clickable, laid out with the incoming round in place.
        std::vector<Node> shown;
        Str steered;
        const std::vector<Node>& placed() const {return shown.empty()?nodes:shown;}
        static Str clock(int seconds){return Str(seconds/60)+":"+Str(seconds%60).paddedLeft('0',2);}
        Str renderNote() const {
            if(!incoming.isObject())return {};
            int left=int(incoming["left"]),queued=int(incoming["queued"]);
            return Str(juce::roundToInt(100*float(incoming["fraction"])))+"%"+(left>=0?"   /   about "+clock(left)+" left":"   /   "+clock(int(incoming["elapsed"]))+" so far")
                   +(queued?"   /   "+Str(queued)+" queued":Str());
        }
        void drawIncoming(juce::Graphics& g,const Node& n){
            auto mint=accent(2),gold=C(0xffffbd75),dim=C(0xff95a8be);
            int x=int(n.x),y=int(n.y),done=incoming["waves"].size();
            float phase=float(juce::Time::getMillisecondCounter()%1600)/1600.f;
            g.setColour(C(0xf3192434));ruin::fillRoundedRectangle(g, n.x,n.y,247,n.height(),10);
            juce::Path border,dashes;
            border.addRoundedRectangle(n.x,n.y,247,n.height(),10);
            const float dash[]={6,4};
            juce::PathStrokeType(1.7f).createDashedStroke(dashes,border,dash,2);
            g.setColour(gold);g.fillPath(dashes);
            text(g,incoming["section"].toString().toUpperCase()+"  /  "+incoming["heat"].toString()+"%",x+13,y+3,132,29,15,gold,true);
            int left=int(incoming["left"]);
            float fraction=juce::jlimit(0.f,1.f,float(incoming["fraction"]));
            text(g,Str(juce::roundToInt(100*fraction))+"%"+(left>=0?"   "+clock(left):Str()),x+150,y+3,82,29,14,dim,true,juce::Justification::centredRight);
            g.setColour(C(0xff34485d));ruin::fillRoundedRectangle(g, n.x+13,n.y+33,221,3,1);
            if(fraction>0){g.setColour(mint);ruin::fillRoundedRectangle(g, n.x+13,n.y+33,221.f*fraction,3,1);}
            for(int i=0;i<n.count;++i){
                int cy=y+62+38*i;
                auto ink=i<done?mint:i==done?gold:dim;
                g.setColour(ink.withAlpha(i==done?.14f:.065f));ruin::fillRoundedRectangle(g, n.x+10,cy-16.f,227,32,5);
                text(g,Str::charToString('A'+i),x+17,cy-14,20,28,15,ink,true);
                text(g,incoming["depths"][i].toString()+"%",x+37,cy-14,43,28,13,ink,true);
                auto wave=i<done?incoming["waves"][i]:juce::var();
                if(wave.size()){
                    for(int k=0;k<78;++k){
                        float a=juce::jmax(.65f,float(wave[k*wave.size()/78])*11);
                        g.setColour(mint);g.fillRect(x+80.f+k,cy-a,1.f,2*a);
                    }
                }else{
                    for(int k=0;k<19;++k){
                        float light=i==done?juce::jmax(0.f,1.f-std::abs(k-26*phase+4)/5.f):0.f;
                        g.setColour(ink.withAlpha(.28f+.7f*light));ruin::fillRoundedRectangle(g, x+80.f+4*k,cy-1.f-5*light,2,2+10*light,1);
                    }
                }
                text(g,i<done?"Ready":i==done?"Rendering":"Queued",x+161,cy-14,69,28,12,ink,true,juce::Justification::centred);
            }
        }
        void drawQueued(juce::Graphics& g,const Node& n){
            auto job=incoming["pending"][n.queued-1];
            auto ink=C(0xff95a8be);
            int x=int(n.x),y=int(n.y);
            g.setColour(C(0xb0141d2a));ruin::fillRoundedRectangle(g, n.x,n.y,247,n.height(),10);
            juce::Path frame,dashes;
            frame.addRoundedRectangle(n.x,n.y,247,n.height(),10);
            const float dash[]={4.f,6.f};
            juce::PathStrokeType(1.5f).createDashedStroke(dashes,frame,dash,2);
            g.setColour(ink.withAlpha(.8f));g.fillPath(dashes);
            text(g,job["section"].toString().toUpperCase()+"  /  "+job["heat"].toString()+"%",x+13,y+3,150,29,15,ink,true);
            text(g,"QUEUED "+Str(n.queued),x+150,y+3,84,29,12,ink.withAlpha(.8f),true,juce::Justification::centredRight);
            for(int i=0;i<n.count;++i){
                int cy=y+62+38*i;
                g.setColour(ink.withAlpha(.06f));ruin::fillRoundedRectangle(g, n.x+10,cy-16.f,227,32,5);
                text(g,Str::charToString('A'+i),x+17,cy-14,20,28,15,ink.withAlpha(.7f),true);
                text(g,job["depths"][i].toString()+"%",x+37,cy-14,43,28,13,ink.withAlpha(.7f),true);
                for(int k=0;k<19;++k){g.setColour(ink.withAlpha(.22f));ruin::fillRoundedRectangle(g, x+80.f+4*k,cy-1.f,2,2,1);}
            }
        }
        Str freshNote()const{
            int n=0;
            for(auto& node:nodes)n+=node.fresh && node.id!=panel.round;
            return n?Str(n)+(n==1?" new round":" new rounds")+"    /    ":Str();
        }
        int previewAction() const {
            if(!panel.busy && panel.developKey && panel.developKey->isVisible() && panel.developKey->isOver())return picked.isEmpty()?2:7;
            if(!panel.busy)for(int i:{2,7,5})
                if(actions[i]->isVisible() && actions[i]->isEnabled() && actions[i]->isOver())return i;
            return -1;
        }
        void paint(juce::Graphics& g)override {
            g.drawImageAt(panel.landscape,0,0);
            auto muted=C(0xffb4c2d3),white=C(0xffedf4ff);
            {
                juce::Graphics::ScopedSaveState lock(g);
                g.reduceClipRegion(0,42,getWidth(),mapTop-42);
                bool live=renderingNode();
                const int op=live?8:previewAction();
                std::vector<Node> projection;
                auto view=origin;
                float z=zoom;
                if(op>=0){
                    auto parent=live?incoming["parent"].toString():op==7?picked:panel.round;
                    for(int j=0;j<int(nodes.size());++j)if(nodes[j].id==parent){
                        projection=nodes;
                        Node child;
                        child.parent=parent;
                        child.port=live?juce::jlimit(0,nodes[j].count-1,int(incoming["port"])):op==7?0:juce::jmax(0,panel.sourceTake.getSelectedItemIndex());
                        child.count=live?incoming["depths"].size():op==5?1:juce::jmax(1,panel.howMany.getSelectedId());
                        child.saved=op==5;
                        // Rounds precede library snapshots in the persisted graph.
                        auto add=[&](const Node& ghost){
                            auto pos=projection.end();
                            if(!ghost.saved)pos=std::find_if(projection.begin(),projection.end(),[](const Node& n){return n.saved;});
                            projection.insert(pos,ghost);
                        };
                        add(child);
                        if(live)for(int q=0;q<incoming["pending"].size();++q){
                            auto job=incoming["pending"][q];
                            auto host=std::find_if(nodes.begin(),nodes.end(),[&](const Node& n){return n.id==job["parent"].toString();});
                            if(host==nodes.end() || job["depths"].size()<1 || job["depths"].size()>maxTakes)continue;
                            Node next;
                            next.parent=host->id;
                            next.port=host->saved?0:juce::jlimit(0,host->count-1,int(job["port"]));
                            next.count=job["depths"].size();
                            next.queued=q+1;
                            add(next);
                        }
                        float w=0,h=0;
                        arrangeNodes(projection,w,h);
                        auto& src=*std::find_if(projection.begin(),projection.end(),[&](const Node& n){return n.id==parent;});
                        auto& dest=*std::find_if(projection.begin(),projection.end(),[](const Node& n){return n.id.isEmpty() && !n.queued;});
                        if(checkingPreview)previewPlaced=(dest.x==src.x+328.f && dest.parent==src.id);
                        float port=src.y+62+38*dest.port;
                        float top=juce::jmin(dest.y,port-22),bottom=juce::jmax(dest.y+dest.height(),port+22),right=dest.x+247;
                        for(auto& n:projection)if(n.queued){top=juce::jmin(top,n.y);bottom=juce::jmax(bottom,n.y+n.height());right=juce::jmax(right,n.x+247);}
                        // A hover preview borrows the camera. A real render moves it once, then leaves it to the listener.
                        auto job=live?incoming["parent"].toString()+"/"+incoming["section"].toString()+"/"+incoming["round"].toString()+"/"+Str(incoming["pending"].size()):Str();
                        if((!live || steered!=job) && (view.x+src.x*z<8 || view.x+right*z>904 ||
                           view.y+top*z<48 || view.y+bottom*z>mapTop-6)){
                            z=juce::jlimit(.5f,1.16f,264.f/(bottom-top));
                            view={456-(src.x+287.5f)*z,180-(top+bottom)*.5f*z};
                            if(live){origin=view;zoom=z;}
                        }
                        if(live)steered=job;
                        break;
                    }
                }
                if(!live)steered.clear();
                if(live)shown=projection;else shown.clear();
                auto& graph=projection.empty()?nodes:projection;
                g.addTransform(juce::AffineTransform::scale(z).translated(view.x,view.y));
                for(auto& n:graph)for(int j:n.children) {
                    auto& c=graph[j];
                    float x=n.x+247,y=n.y+62+(n.saved?0:c.port*38);
                    juce::Path curve;
                    curve.startNewSubPath(x,y);
                    curve.cubicTo(x+45,y,c.x-45,c.y+43,c.x,c.y+43);
                    auto ink=c.queued?C(0xff95a8be):c.id.isEmpty()?accent(2):n.saved?accent(2):accent(c.port+1);
                    if(c.queued){
                        juce::Path dashes;
                        const float dash[]={5.f,5.f};
                        juce::PathStrokeType(1.6f).createDashedStroke(dashes,curve,dash,2);
                        g.setColour(ink.withAlpha(.6f));g.fillPath(dashes);
                        g.fillEllipse(x-3,y-3,6,6);
                        continue;
                    }
                    g.setColour(ink.withAlpha(.12f));g.strokePath(curve,juce::PathStrokeType(8));
                    g.setColour(ink.withAlpha(.84f));g.strokePath(curve,juce::PathStrokeType(c.id.isEmpty()?3.f:1.8f));
                    g.fillEllipse(x-3,y-3,6,6);
                }
                for(auto& n:graph) {
                    int x=int(n.x),y=int(n.y);
                    if(n.id.isEmpty()){
                        if(n.queued){drawQueued(g,n);continue;}
                        if(live){drawIncoming(g,n);continue;}
                        auto ink=accent(2);
                        g.setColour(C(0xea153735));ruin::fillRoundedRectangle(g, n.x,n.y,247,n.height(),10);
                        juce::Path frame,dashes;
                        frame.addRoundedRectangle(n.x,n.y,247,n.height(),10);
                        const float dash[]={7.f,5.f};
                        juce::PathStrokeType(2).createDashedStroke(dashes,frame,dash,2);
                        g.setColour(ink);g.fillPath(dashes);
                        text(g,n.saved?Str("Approval preview"):Str(n.count)+(n.count==1?" new take":" new takes"),x+14,y+6,158,30,17,ink,true);
                        text(g,"GHOST",x+178,y+6,60,30,12,ink,true);
                        for(int i=0;i<n.count;++i){
                            int cy=y+62+i*38;
                            g.setColour(ink.withAlpha(.11f));ruin::fillRoundedRectangle(g, n.x+10,cy-16.f,227,32,5);
                            text(g,n.saved?"V":Str::charToString('A'+i),x+20,cy-14,28,28,16,ink,true);
                            if(n.saved)text(g,"Snapshot of "+primary(),x+46,cy-14,185,28,14,white,true);
                            else for(int k=0;k<19;++k){
                                g.setColour(accent(i+1).withAlpha(.55f));g.fillRect(x+47+9*k,cy-1,5,2);
                            }
                        }
                        continue;
                    }
                    bool current=n.saved ? panel.active()==-5 && picked==n.id : panel.round==n.id;
                    C color=n.saved?accent(2):current?accent(panel.sourceTake.getSelectedId()):muted;
                    float h=n.height();
                    g.setColour(C(0x4f020711));ruin::fillRoundedRectangle(g, n.x+2,n.y+5,247,h,10);
                    metal(g,{n.x,n.y,247,h},current?C(0xff303e51):C(0xff212e40),C(0xff101925),10);
                    if(n.fresh && !current){
                        g.setColour(accent(2).withAlpha(.16f));g.drawRoundedRectangle(n.x-2,n.y-2,251,h+4,12,4);
                        g.setColour(accent(2));g.drawRoundedRectangle(n.x,n.y,247,h,10,1.6f);
                        ruin::fillRoundedRectangle(g, n.x+14,n.y-9,42,17,8.5f);
                        text(g,"NEW",x+14,y-9,42,17,11,C(0xff0b191d),true,juce::Justification::centred);
                    }else{g.setColour(current?color:C(0xff405169));g.drawRoundedRectangle(n.x,n.y,247,h,10,current?2.2f:1.f);}
                    auto part=n.saved?color:sectionColour(n.section.isEmpty()?Str("Low"):n.section);
                    if(!n.saved){
                        // The section this round writes for, in the minimap's colours.
                        g.setColour(part);ruin::fillRoundedRectangle(g, n.x+4,n.y+12,3.5f,h-24,1.5f);
                        if(n.root){
                            auto tag="ROOT  /  "+roleWord(roleOf(n.section));
                            int w=juce::roundToInt(juce::GlyphArrangement::getStringWidth(juce::Font(juce::FontOptions(11.f,juce::Font::bold)),tag))+20;
                            float px=n.x+(n.fresh && !current?62.f:14.f);
                            g.setColour(C(0xff101822));ruin::fillRoundedRectangle(g, px,n.y-9,float(w),17,8.5f);
                            g.setColour(part);g.drawRoundedRectangle(px,n.y-9,float(w),17,8.5f,1.2f);
                            text(g,tag,int(px),y-9,w,17,11,part,true,juce::Justification::centred);
                        }
                    }
                    text(g,n.title,x+14,y+6,142,28,17,white,true);
                    text(g,n.rejected?"REJECTED":n.subtitle,x+155,y+6,80,28,12,n.rejected?color:part,true,juce::Justification::centredRight);
                    for(int i=0;i<n.count;++i) {
                        int cy=y+62+38*i;
                        auto col=accent(n.saved?n.port+1:i+1);
                        bool hover=hoverNode==n.id && hoverRow==i;
                        bool on=current && (n.saved || panel.active()==i+1);
                        g.setColour(on?col.withAlpha(.21f):hover?C(0xff2b394a):C(0xff111927));ruin::fillRoundedRectangle(g, float(x+10),cy-16.f,227,32,5);
                        if(hover && !hoverZone && !n.saved){
                            g.setColour(col);
                            if(on && panel.playing()){g.fillRect(x+19,cy-6,4,12);g.fillRect(x+26,cy-6,4,12);}
                            else {juce::Path arrow;arrow.addTriangle(x+19.f,cy-7.f,x+19.f,cy+7.f,x+30.f,float(cy));g.fillPath(arrow);}
                        }else text(g,n.saved?"V":Str::charToString('A'+i),x+20,cy-13,23,26,16,col,true);
                        if(!n.saved && n.id==panel.round && picked.isEmpty() && panel.sourceTake.getSelectedItemIndex()==i){
                            g.setColour(col);g.drawRoundedRectangle(float(x+10),cy-16.f,227,32,5,1.5f);
                        }
                        if(!n.saved && n.ratings[i]){
                            g.setColour(n.ratings[i]>0?accent(2):C(0xffff887e));
                            g.fillEllipse(x+29.f,cy-13.f,13,13);
                            g.setColour(C(0xff102030));g.fillRect(x+32,cy-7,7,2);
                            if(n.ratings[i]>0)g.fillRect(x+35,cy-10,2,8);
                        }
                        auto& w=n.waves[i];
                        g.setColour(col.withAlpha(on?1.f:.72f));
                        for(int k=0;k<w.size();++k){
                            float amp=juce::jmax(.6f,float(w[k])*10);
                            g.fillRect(x+43.f+0.94f*k,cy-amp,1.f,2*amp);
                        }
                        if(n.custom[i])editMark(g,x+116.f,cy-15.f);
                        auto hot=hover && hoverZone==3;
                        g.setColour(hot?accent(4):C(0xff40352d));
                        ruin::fillRoundedRectangle(g, x+129.f,cy-12.f,30,24,5);
                        g.setColour(hot?C(0xff131923):C(0xffffc37e));
                        for(int j=0;j<3;++j)ruin::fillRoundedRectangle(g, x+135.f+7*j,cy+2.f-5*j,4,5.f+5*j,1);
                        if(!n.saved){
                            bool pinned=refs.contains(n.id+":"+Str::charToString('A'+i));
                            switchGlyph(g,x+167.f,cy-11.f,pinned,hover && hoverZone==1?white:accent(2),.95f);
                            text(g,"Ref",x+163,cy,33,13,11,pinned?accent(2):white,true,juce::Justification::centred);
                        }
                        g.setColour(hover && hoverZone==2?C(0xff53728d):C(0xff34455a));ruin::fillRoundedRectangle(g, x+200.f,cy-11.f,33,22,4);
                        g.setColour(white);
                        for(int j=0;j<3;++j)g.fillEllipse(x+209.f+6*j,cy-1.5f,3.f,3.f);
                        if(on && panel.meters[3]>0) {
                            g.setColour(white);g.drawVerticalLine(x+43+int(81*panel.meters[2]/panel.meters[3]),cy-13.f,cy+13.f);
                        }
                    }
                }
            }
            drawMap(g);
            text(g,hoverBlock>=0 && !renderingNode()?blockHint(blocks[hoverBlock]):renderingNode()?Str("Rendering   /   ")+incoming["source"].toString()+"   to   "+incoming["section"].toString()+"   /   "+incoming["stage"].toString():previewAction()>=0?Str("Preview only    /    ")+referenceSummary():hoverNode.isEmpty()?freshNote()+"Pin with Ref    /    Double-click to mix    /    Drag to pan":
                    hoverZone==3?Str("Develop   /   Change heat, write a transition or start Song Two"):
                    hoverZone==2?Str("Actions   /   Branch, edit or approve"):
                    hoverZone==1?Str("Reference   /   Pin or unpin for the next branch"):
                    hoverNode.length()>5?Str("Preview saved snapshot"):"Listen   /   R"+hoverNode+"   /   Take "+Str::charToString('A'+hoverRow),112,3,408,35,14,muted);
            text(g,"Find current",532,3,110,35,14,accent(2),true);
            text(g,Str(int(zoom*100))+"%",650,3,70,35,14,muted);
            for(int i=0;i<3;++i) {
                g.setColour(C(0xff2b3648));ruin::fillRoundedRectangle(g, float(731+58*i),6,50,29,5);
                text(g,i==0?"-":i==1?"+":"Fit",731+i*58,6,50,29,16,white,true,juce::Justification::centred);
            }
            metal(g,{0,357,912,75},C(0xff202a36),C(0xff151c26),4);
            g.setColour(C(0xff3d4856));g.drawHorizontalLine(357,0,912);
            int index=panel.sourceTake.getSelectedItemIndex();
            int rating=index>=0 && picked.isEmpty()?votes[index]:0;
            Str vote=picked.isNotEmpty()?"SAVED SOURCE":rating>0?"LIKED   /   Click again to clear":rating<0?"DISLIKED   /   Click again to clear":"RATE TAKE "+letter()+"   /   OPTIONAL";
            text(g,vote,14,357,233,28,13,rating<0?C(0xffff887e):accent(2),true);
            text(g,referenceSummary().replace("From  ","Note for new takes from  "),257,357,refs.size()?525:314,28,14,white,true);
            if(!refs.size() && !(hoverNode.isNotEmpty() && hoverZone==1)){
                text(g,"All takes",575,357,96,28,13,muted,true);
                text(g,Str(int(advice["likes"]))+" liked",674,357,92,28,13,accent(2),true);
                text(g,Str(int(advice["dislikes"]))+" disliked",768,357,132,28,13,C(0xffff9489),true);
            }
            if(hoverNode.isNotEmpty() && hoverZone==1){
                auto ref=hoverNode+":"+Str::charToString('A'+hoverRow);
                auto msg=refs.contains(ref)?Str("-  Unpin R")+ref:refs.size()>=4?Str("4 pins full"):Str("+  Pin R")+ref;
                g.setColour(C(0xff253f49));ruin::fillRoundedRectangle(g, 644,359,142,24,5);
                text(g,msg,651,358,130,26,14,accent(2),true);
            }
            if(refs.size())text(g,"Clear pins",800,357,105,28,14,white,true);
        }
        // The natural next section after this take: a drop after a build, a build after a level, a breakdown after High.
        juce::var nextStep(Str id,int index,bool saved) const {
            auto data=juce::JSON::parse(panel.root.getChildFile("state.json"));
            auto rr=saved?findEntry(data,id)["round"].toString():id;
            auto section=data["rounds"][juce::Identifier(rr)]["section"].toString();
            if(section.isEmpty())section="Low";
            juce::ignoreUnused(index);
            return advice["continue"][juce::Identifier(section)];
        }
        void developMenu(Str id,int index,bool saved){
            if(panel.busy)return;
            auto data=juce::JSON::parse(panel.root.getChildFile("state.json"));
            auto entry=saved?findEntry(data,id):juce::var();
            auto rr=saved?entry["round"].toString():id;
            auto letter=saved?entry["letter"].toString():Str::charToString('A'+index);
            auto section=data["rounds"][juce::Identifier(rr)]["section"].toString();
            if(section.isEmpty())section="Low";
            auto routes=advice["develop"][juce::Identifier(section)];
            if(!routes.isObject()){
                panel.status.setText("Preparing Develop choices. Try again in a moment.",juce::dontSendNotification);return;
            }
            auto origin=saved?"@"+id:id+":"+letter;
            auto source=saved?entry["name"].toString():"R"+rr+" "+letter;
            juce::PopupMenu menu;
            menu.addSectionHeader("Develop  /  "+source+"  /  "+section);
            juce::StringArray ops;
            auto offer=[&](Str op,Str label){
                auto dest=routes[juce::Identifier(op)].toString();
                if(dest.isEmpty())return;
                ops.add(op);
                menu.addItem(ops.size(),label+"     /     "+dest);
            };
            auto onward=advice["continue"][juce::Identifier(section)];
            if(onward.isObject()){
                ops.add(onward["op"].toString());
                menu.addItem(ops.size(),"Continue     /     "+onward["label"].toString());
            }
            Str landing;
            for(auto& ref:refs)if(ref!=rr+":"+letter){landing=" toward R"+ref;break;}
            auto rows=advice["developMenu"][juce::Identifier(section)];
            if(auto* list=rows.getArray()){
                // The engine names every operation it can run from this section.
                Str group;
                for(auto& row:*list){
                    auto op=row["op"].toString(),dest=row["dest"].toString();
                    if(op.isEmpty()||dest.isEmpty())continue;
                    if(row["group"].toString()!=group){
                        group=row["group"].toString();
                        menu.addSeparator();
                        menu.addSectionHeader(group);
                    }
                    ops.add(op);
                    auto label=row["label"].toString()+((op=="build"||op=="fall")?landing:Str());
                    menu.addItem(ops.size(),label+"     /     "+dest);
                }
                menu.addSeparator();
            }else{
                offer("up","Increase intensity");
                offer("down","Decrease intensity");
                offer("explore","Explore alternatives");
                menu.addSeparator();
                offer("build","Create build"+landing);
                offer("fall","Create breakdown"+landing);
                offer("song",section.startsWith("Alt")?"Develop Song One":"Develop Song Two");
            }
            menu.addSubMenu("Start a new part from "+source,partsMenu(1000));
            menu.addSeparator();
            menu.addSectionHeader(panel.howMany.getText()+" new takes   /   "+Str(int(panel.depthB.getValue()))+"% to "+Str(int(panel.depthC.getValue()))+"%   /   length is set per section on the map");
            auto safe=juce::Component::SafePointer<Tree>(this);
            auto track=panel.trackId;
            auto current=panel.round;
            menu.showMenuAsync(juce::PopupMenu::Options(),[safe,ops,track,current,origin](int i){
                if(!safe || i<1)return;
                auto& p=safe->panel;
                if(p.busy || p.trackId!=track || p.round!=current)return;
                if(i>=1000 && i-1000<int(safe->blocks.size())){safe->startPart(safe->blocks[size_t(i-1000)].name,origin);return;}
                if(i>ops.size())return;
                p.observeProject(true);
                p.send("Develop "+ops[i-1]+" "+origin);
            });
        }
        // Deleting a round removes its audio for good. Say what stays before sending anything.
        void deleteMenu(Str id){
            const Node* found=nullptr;
            for(auto& n:nodes)if(n.id==id && !n.saved)found=&n;
            if(!found||panel.busy)return;
            int likes=0,dislikes=0,later=0,snapshots=0;
            for(int i=0;i<found->count;++i){likes+=found->ratings[i]>0;dislikes+=found->ratings[i]<0;}
            for(int j:found->children)(nodes[j].saved?snapshots:later)++;
            juce::PopupMenu menu;
            menu.addSectionHeader("Delete R"+id+"   /   "+Str(found->count)+(found->count==1?" take":" takes")+" and their audio, permanently");
            if(snapshots){
                menu.addSectionHeader("Its snapshots keep it in the graph. Move them to trash first.");
                menu.showMenuAsync(juce::PopupMenu::Options());
                return;
            }
            menu.addSectionHeader(likes+dislikes?Str(likes)+" liked and "+Str(dislikes)+" disliked keep guiding new takes"
                                               :Str("No ratings here. Like or dislike a take first to keep its influence."));
            if(later)menu.addSectionHeader(later==1?"The round branched from it moves up one step":"The rounds branched from it move up one step");
            menu.addSeparator();
            menu.addItem(1,"Delete R"+id);
            menu.addItem(2,"Keep it");
            auto safe=juce::Component::SafePointer<Tree>(this);
            auto track=panel.trackId;
            auto current=panel.round;
            menu.showMenuAsync(juce::PopupMenu::Options(),[safe,id,track,current](int op){
                if(!safe || op!=1)return;
                auto& p=safe->panel;
                if(p.busy || p.trackId!=track || p.round!=current)return;
                safe->pendingOp.clear();
                p.send("Delete round "+id);
            });
        }
        void nodeMenu(const Node& n,int index){
            juce::PopupMenu menu;
            Str id=n.id;
            bool saved=n.saved;
            auto l=Str::charToString('A'+index);
            menu.addSectionHeader(saved?n.title:"Round "+id+"   /   Take "+l);
            menu.addItem(1,"Listen    /    Preview");
            auto onward=nextStep(id,index,saved);
            if(onward.isObject())menu.addItem(11,"Continue    /    "+onward["label"].toString());
            menu.addItem(9,"Develop...");
            bool negative=!saved && n.ratings[index]<0;
            menu.addItem(2,saved?"Fork new variations":negative?"Branch without liking":"Like and branch");
            if(!saved){
                menu.addItem(3,"Edit in MAGDA");
                menu.addItem(4,"Open instrument lanes");
                menu.addItem(5,"Test in Heat Lab    /    Preview");
                menu.addSeparator();
                menu.addItem(6,"Save draft");
                menu.addItem(7,"Approve take    /    Library");
                menu.addItem(8,refs.contains(id+":"+l)?"Unpin reference":"Pin as reference");
            }
            menu.addSeparator();
            menu.addItem(10,saved?"Move snapshot to trash":"Delete round...",saved||nodes.size()>1);
            auto safe=juce::Component::SafePointer<Tree>(this);
            menu.showMenuAsync(juce::PopupMenu::Options(),[safe,id,l,index,saved,negative](int op){
                if(!safe||op<1||safe->panel.busy)return;
                auto& t=*safe.getComponent();
                if(op==9){t.developMenu(id,index,saved);return;}
                if(op==11){
                    auto next=t.nextStep(id,index,saved);
                    if(!next.isObject())return;
                    t.panel.observeProject(true);
                    t.panel.send("Develop "+next["op"].toString()+" "+(saved?"@"+id:id+":"+l));
                    return;
                }
                if(op==10){
                    if(saved){
                        if(t.picked==id)t.picked.clear();
                        t.panel.send("Delete",id);
                        t.update();
                    }else t.deleteMenu(id);
                    return;
                }
                if(saved){
                    int j=t.panel.ids.indexOf(id);
                    if(j<0)return;
                    t.picked=id;
                    t.panel.variation.setSelectedItemIndex(j,juce::dontSendNotification);
                    t.panel.send(op==2?"Branch":"Preview");
                    t.update();return;
                }
                if(op==8){t.pin(id+":"+l);return;}
                t.picked.clear();
                if(op==1){t.pendingOp.clear();t.panel.jump(id,index);return;}
                auto action=juce::StringArray{"","",negative?Str("Generate"):"Prefer "+l,"Edit source","Mixer","Try","Save source","Approve source"}[op];
                if(t.panel.round==id){
                    t.panel.sourceTake.setSelectedId(index+1,juce::dontSendNotification);
                    if(t.panel.active() && t.panel.active()!=index+1)t.panel.send("Stop");
                    t.panel.perform(action);
                }else{
                    t.pendingOp=action;t.panel.jump(id,index);
                }
            });
        }
        void mouseDown(const juce::MouseEvent&)override {start=origin;}
        void mouseDrag(const juce::MouseEvent& e)override {if(e.getDistanceFromDragStart()>4 && e.getMouseDownY()>=42 && e.getMouseDownY()<mapTop){hoverNode.clear();origin=start+e.getOffsetFromDragStart().toFloat();repaint();}}
        void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& w)override {
            scale(std::exp(juce::jlimit(-.6f,.6f,w.deltaY*1.6f)),e.position);
        }
        void mouseMagnify(const juce::MouseEvent& e,float amount)override {scale(amount,e.position);}
        void mouseUp(const juce::MouseEvent& e)override {
            grabKeyboardFocus();
            if(e.getDistanceFromDragStart()>4)return;
            if(e.y<42) {
                if(e.x>=847)fit();
                else if(e.x>=532 && e.x<645)follow();
                else if(e.x>=731)scale(e.x>=789?1.22f:.82f,{456,215});
                return;
            }
            if(e.y>=357 && e.y<385 && e.x>790){refs.clear();repaint();return;}
            if(e.y>=mapTop && e.y<357){barsMenu(blockAt(e.getPosition()));return;}
            if(e.y>=357||panel.busy)return;
            auto pt=(e.position-origin)/zoom;
            for(auto& n:placed()) {
                if(n.id.isEmpty() || pt.x<n.x || pt.x>n.x+247 || pt.y<n.y+44 || pt.y>n.y+n.height()-8)continue;
                int i=juce::jlimit(0,n.count-1,int(pt.y-n.y-44)/38);
                if(pt.x>=n.x+128 && pt.x<=n.x+160 && !e.mods.isPopupMenu()){developMenu(n.id,i,n.saved);return;}
                if(!n.saved&&pt.x>n.x+160 && pt.x<n.x+199 && !e.mods.isPopupMenu()){
                    pin(n.id+":"+Str::charToString('A'+i));return;
                }
                if(pt.x>=n.x+199 || e.mods.isPopupMenu()){nodeMenu(n,i);return;}
                if(e.getNumberOfClicks()>1) {
                    if(!n.saved){
                        if(panel.round==n.id){panel.showMix(i);panel.showPage(1);}
                        else {pendingOp="Mixer";panel.jump(n.id,i);}
                    }
                    return;
                }
                if(n.saved) {
                    picked=n.id;
                    panel.variation.setSelectedItemIndex(panel.ids.indexOf(n.id),juce::dontSendNotification);
                    panel.send("Preview");
                } else {
                    picked.clear();
                    if(n.id==panel.round && panel.active()==i+1){panel.sourceTake.setSelectedId(i+1,juce::dontSendNotification);panel.send("Pause");}
                    else {pendingOp.clear();panel.jump(n.id,i);}
                }
                update();
                return;
            }
        }
    } tree{*this};
    Key* canonButton=nullptr;
    struct Canon : juce::Component {
        SamuraiPanel& panel;
        juce::ComboBox section,member;
        Key toggle{"Phrases","Phrases",G::grid};
        bool phrases=false;
        int first=0;
        void updateToggle(){
            toggle.tint=mint;
            toggle.lit=phrases;
            if(buttons.size()>=3){
                buttons[1]->caption=phrases?"Play primaries":"Play mix";
                buttons[1]->setBounds(phrases?345:428,336,phrases?164:106,34);
                buttons[2]->caption=phrases?"Add from Library":"Add";
                buttons[2]->setBounds(phrases?520:546,336,phrases?200:80,34);
            }
            toggle.caption="Phrases  /  "+Str(members.size());
            toggle.repaint();
        }
        juce::Slider heatControl,weight;
        int odds(Str id)const{
            auto& v=state["weights"][juce::Identifier(current())][juce::Identifier(Str(band))][juce::Identifier(roles[row])][juce::Identifier(id)];
            return juce::jlimit(1,100,int(v));
        }
        void syncWeight(){
            auto i=member.getSelectedItemIndex();
            first=juce::jlimit(0,juce::jmax(0,members.size()-6),juce::jlimit(i-5,juce::jmax(i,0),first));
            weight.setEnabled(i>=0);
            updateToggle();
            weight.setValue(i<0?1:odds(members[i]),juce::dontSendNotification);
            repaint();
        }
        juce::StringArray names,roles{"Bed","Drums","Bass","Synth","Band","Lead","Vox","SlowMotion","Other"},members;
        juce::var state,sections;
        int row=0,band=0;
        juce::OwnedArray<Key> buttons;
        C gold{0xffffc068}, mint{0xff76e3c7}, muted{0xffacb7b8}, white{0xfff4f1e9};
        Str current()const {return names[section.getSelectedItemIndex()];}
        bool available(int i)const {
            auto& spec=sections[section.getSelectedItemIndex()];
            return spec["layers"].hasProperty(roles[i]);
        }
        juce::StringArray poolFor(Str name,int col,int i)const {
            juce::StringArray result;
            auto& entries=state["canon"][juce::Identifier(name)][juce::Identifier(Str(col))][juce::Identifier(roles[i])];
            if(auto* pool=entries.getArray())for(auto& identity:*pool){
                auto id=identity.toString();
                if(auto* vars=state["variations"].getArray())for(auto& v:*vars)
                    if(v["id"].toString()==id && bool(v["approved"]) && !bool(v["deleted"])) {
                        result.add(id);break;
                    }
            }
            return result;
        }
        Str label(Str id)const {
            if(auto* vars=state["variations"].getArray())for(auto& v:*vars)
                if(v["id"].toString()==id)return v["round"].toString()+v["letter"].toString()+"   "+v["name"].toString();
            return {};
        }
        explicit Canon(SamuraiPanel& owner):panel(owner) {}
        void setup(juce::var plan) {
            sections=plan["sections"];
            if(auto* specs=sections.getArray())for(auto& spec:*specs)names.add(spec["name"].toString());
            section.setBounds(14,11,201,34);
            toggle.setBounds(326,11,196,34);addAndMakeVisible(toggle);
            toggle.onClick=[this]{phrases=!phrases;updateToggle();panel.syncWorkspace();repaint();};
            heatControl.setRange(0,100,1);
            heatControl.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
            heatControl.setColour(juce::Slider::trackColourId,gold);
            heatControl.setColour(juce::Slider::thumbColourId,gold);
            heatControl.setBounds(559,12,212,33);
            heatControl.getValueObject().referTo(panel.heat.getValueObject());
            heatControl.onValueChange=[this] {
                int h=int(heatControl.getValue());
                if(isVisible()){panel.heat.setValue(h,juce::dontSendNotification);panel.send("Heat");}
                int j=h<30?0:h<65?1:2;
                if(isVisible() && band!=j)select(row,j,false);
            };
            addAndMakeVisible(heatControl);
            member.setBounds(14,336,319,34);
            for(auto* b:{&section,&member}){
                addAndMakeVisible(b);
                b->setColour(juce::ComboBox::textColourId,mint);
            }
            section.onChange=[this] {
                if(panel.active()==-6)panel.send("Stop");
                row=0;
                while(row<7 && !available(row))++row;
                select(row,band,false);
            };
            weight.setBounds(85,377,240,30);
            weight.setRange(1,100,1);
            weight.setTextBoxStyle(juce::Slider::TextBoxRight,false,47,26);
            weight.setColour(juce::Slider::trackColourId,gold);
            weight.setColour(juce::Slider::thumbColourId,gold);
            weight.onValueChange=[this]{repaint();};
            addAndMakeVisible(weight);
            member.onChange=[this] {
                syncWeight();
            };
            member.setTextWhenNothingSelected("No approved variation in this slot");
            auto button=[this](Str op,Str caption,G glyph,int x,int w){
                auto* b=buttons.add(new Key(op,caption,glyph));
                b->setBounds(x,336,w,34);
                b->onStateChange=[this]{repaint();};
                b->onClick=[this,op] {
                    auto scope=current()+" "+Str(band)+" ";
                    if(op=="Solo" || op=="Mix") {
                        panel.send("Listen "+scope+(op=="Solo"?roles[row]:Str("All")));
                        return;
                    }
                    bool usesMember=op=="Remove" || op=="Weight";
                    auto target=usesMember?members[member.getSelectedItemIndex()]:panel.ids[panel.variation.getSelectedItemIndex()];
                    if(target.isEmpty())return;
                    panel.send("Canon "+op+" "+scope+roles[row]+(op=="Weight"?" "+Str(int(weight.getValue())):Str()),target);
                };
                addAndMakeVisible(b);
                return b;
            };
            button("Solo","Solo",G::solo,341,81);
            button("Mix","Play mix",G::play,428,106)->lit=true;
            buttons.getLast()->tint=mint;
            button("Add","Add",G::plus,546,80);
            auto* primary=button("Primary","Set primary",G::pin,632,144);
            primary->tint=gold;primary->lit=true;
            button("Remove","Remove",G::minus,782,116);
            button("Weight","Apply weight",G::select,438,150)->setTopLeftPosition(438,376);
        }
        void refresh(const juce::var& data) {
            state=data;
            int idx=section.getSelectedItemIndex();
            if(idx<0)idx=names.indexOf("Low");
            section.clear(juce::dontSendNotification);
            for(int i=0;i<names.size();++i) {
                int used=0;
                for(int j=0;j<roles.size();++j)for(int k=0;k<3;++k)
                    if(!poolFor(names[i],k,j).isEmpty())++used;
                section.addItem(names[i]+"   /   "+Str(used)+" slots",i+1);
            }
            section.setSelectedItemIndex(idx,juce::dontSendNotification);
            select(row,band,false);
        }
        void select(int i,int col,bool follow) {
            row=i;band=col;
            if(follow) {
                int heat=int(panel.heat.getValue());
                if((heat<30?0:heat<65?1:2)!=band)
                {
                    panel.heat.setValue(band==0?25:band==1?50:90,juce::dontSendNotification);
                    panel.send("Heat");
                }
            }
            auto oldMember=members[member.getSelectedItemIndex()];
            members=poolFor(current(),band,row);
            int sum=0;
            for(auto& id:members)sum+=odds(id);
            member.clear(juce::dontSendNotification);
            for(int j=0;j<members.size();++j)
                member.addItem((j?Str("Alt  /  "):Str("Primary  /  "))+Str(100.*odds(members[j])/sum,1)+"%  /  "+label(members[j]),j+1);
            if(members.size())member.setSelectedId(1+juce::jmax(0,members.indexOf(oldMember)),juce::dontSendNotification);
            syncWeight();
            repaint();
        }
        void mouseWheelMove(const juce::MouseEvent&,const juce::MouseWheelDetails& wheel)override{
            if(phrases && wheel.deltaY!=0){
                first=juce::jlimit(0,juce::jmax(0,members.size()-6),first+(wheel.deltaY>0?-1:1));
                repaint();
            }
        }
        void mouseDown(const juce::MouseEvent& e)override {
            if(panel.busy || e.y<86 || e.y>=86+28*roles.size() || e.x>=896)return;
            int i=(e.y-86)/28;
            if(!phrases){
                if(e.x>=155 && available(i)){
                    select(i,(e.x-155)/247,true);
                    if(e.getNumberOfClicks()==2){phrases=true;updateToggle();panel.syncWorkspace();repaint();}
                }
                return;
            }
            if(e.x<155){if(available(i))select(i,band,false);return;}
            int k=first+(e.y-86)/37;
            if(k>=members.size() || k>=first+6 || (e.y-86)%37>=33)return;
            int index=panel.ids.indexOf(members[k]);
            if(index<0)return;
            member.setSelectedId(k+1,juce::dontSendNotification);syncWeight();
            auto slot=current()+" "+Str(band)+" "+roles[row];
            if(e.x>=569 && e.x<631)panel.send("Phrase "+slot,members[k]);
            if(e.x>=636 && e.x<709)panel.send("Phrase "+slot+" Mix",members[k]);
            if(e.x>=714 && e.x<802 && k>0)panel.send("Canon Primary "+slot,members[k]);
            if(e.x>=807 && e.x<893 && e.getNumberOfClicks()==1)panel.send("Canon Remove "+slot,members[k]);
        }
        void paintPhrases(juce::Graphics& g){
            text(g,roles[row]+"   /   "+Str(band==0?"Low":band==1?"Mid":"High")+" heat",164,54,300,26,15,gold,true);
            text(g,"ODDS",501,54,67,26,12,muted,true);
            text(g,members.size()>6?"Scroll   /   "+Str(first+1)+" - "+Str(first+6)+" of "+Str(members.size()):Str("AUDITION    /    MANAGE"),570,54,315,26,13,muted,true);
            for(int i=0;i<roles.size();++i){
                auto pool=poolFor(current(),band,i);
                int y=86+i*28;
                if(row==i){g.setColour(C(0xff493825));ruin::fillRoundedRectangle(g, 10,float(y),139,26,3);}
                text(g,roles[i],17,y,100,26,14,!available(i)?C(0xff667274):i==row?gold:white,true);
                if(pool.size())text(g,Str(pool.size()),120,y,28,26,14,mint,true);
            }
            if(!members.size())text(g,"No phrases assigned to this layer",188,168,670,42,20,muted,true);
            int total=0;for(auto& id:members)total+=odds(id);
            for(int k=first;k<juce::jmin(first+6,members.size());++k){
                int y=86+37*(k-first);
                bool selected=k==member.getSelectedItemIndex();
                g.setColour(selected?C(0xff28423f):C(0xff1c2931));ruin::fillRoundedRectangle(g, 155,float(y),741,33,4);
                if(selected){g.setColour(mint);g.drawRoundedRectangle(155,float(y),741,33,4,1);}
                text(g,k?"ALT "+Str(k):Str("PRIMARY"),164,y,75,33,13,k?muted:gold,true);
                text(g,label(members[k]),243,y,252,33,14,white,true);
                text(g,Str(100.*odds(members[k])/total,1)+"%",501,y,65,33,14,mint,true);
                auto action=[&](int x,int w,Str title,C col){
                    g.setColour(col.withAlpha(.115f));ruin::fillRoundedRectangle(g, float(x),float(y+3),float(w),27,4);
                    text(g,title,x,y,w,33,13,col,true,juce::Justification::centred);
                };
                bool listening=panel.active()==-6 && int(panel.meters[1580])==panel.ids.indexOf(members[k])+1 && int(panel.meters[1581])==row+1;
                action(569,62,listening && panel.meters[6]>0?"Solo *":"Solo",mint);
                action(636,73,listening && panel.meters[6]==0?"In mix *":"In mix",white);
                if(listening){g.setColour(gold);ruin::fillRoundedRectangle(g, 155.f,y+3.f,4,27,2);}
                if(k)action(714,88,"Promote",gold);
                action(807,86,"Remove",C(0xffff988b));
            }
        }
        void paint(juce::Graphics& g)override {
            ruin::fillAll(g, C(0xff1c2124));
            well(g,1,1,910,429);
            text(g,"CANON",231,8,87,40,21,gold,true);

            text(g,"HEAT   "+Str(int(panel.heat.getValue()))+"%",740,10,152,36,16,gold,true,juce::Justification::centredRight);
            text(g,"LAYER",17,54,125,26,13,muted,true);
            if(phrases)paintPhrases(g);else {
            for(int j=0;j<3;++j){
                int x=155+j*247;
                text(g,j==0?"LOW     0 - 29%":j==1?"MID     30 - 64%":"HIGH     65 - 100%",x+10,54,221,26,14,j==band?gold:muted,true);
                g.setColour(j==band?gold:C(0xff384549));g.fillRect(x,81,243,2);
            }
            for(int i=0;i<roles.size();++i){
                int y=86+28*i;
                bool ok=available(i);
                text(g,roles[i],17,y,134,26,15,!ok?C(0xff667274):i==row?gold:white,true);
                for(int j=0;j<3;++j) {
                    int x=155+j*247;
                    auto pool=poolFor(current(),j,i);
                    bool chosen=i==row && j==band,filled=pool.size()>0;
                    g.setColour(chosen?C(0xff493825):filled?C(0xff183933):ok?C(0xff202c30):C(0xff11191d));
                    ruin::fillRoundedRectangle(g, float(x),float(y),243,26,3);
                    if(chosen){g.setColour(gold);g.drawRoundedRectangle(x+.5f,y+.5f,242,25,3,1);}
                    if(chosen && !panel.busy){
                        int op=-1;
                        for(int k:{2,3,4})if(buttons[k]->isVisible() && buttons[k]->isEnabled() && buttons[k]->isOver())op=k;
                        if(op>=0){
                            auto id=op==4?members[member.getSelectedItemIndex()]:panel.ids[panel.variation.getSelectedItemIndex()];
                            auto ink=op==4?C(0xffff988b):mint;
                            g.setColour(ink.withAlpha(.16f));ruin::fillRoundedRectangle(g, float(x),float(y),243,26,3);
                            text(g,(op==4?Str("-  Remove  "):op==3?Str("Primary  "):members.contains(id)?Str("Already here  "):Str("+  Add  "))+label(id),x+7,y,230,26,13,ink,true);
                            continue;
                        }
                    }
                    if(ok)lamp(g,x+13.f,y+13.f,mint,filled);
                    text(g,!ok?"Not used":filled?label(pool[0]):"Unassigned",x+25,y,179,26,13,filled?mint:ok?muted:C(0xff687579),filled);
                    if(pool.size()>1)text(g,"+"+Str(pool.size()-1),x+207,y,33,26,13,gold,true);
                }
            }
            }
            text(g,"Section  "+current()+"    /    "+Str(band==0?"Low":band==1?"Mid":"High")+" heat    /    "+roles[row]+"    /    "+Str(members.size())+" approved",15,310,675,24,13,gold,true);
            text(g,phrases?"PHRASE LIST":"Double-click for phrases",691,310,204,24,13,muted,true,juce::Justification::centredRight);
            if(members.isEmpty()){
                text(g,panel.approvedCount?"Pick a Library source to add.":"No assignments yet",16,340,321,32,16,white,true);
                text(g,panel.approvedCount?"Add keeps the current primary. Set primary promotes the selected source.":"Approve your first take in Compose. Its audible layers will appear in Low at 0-29% heat.",16,381,877,29,15,muted);
                return;
            }
            int total=int(weight.getValue());
            for(auto& id:members)if(id!=members[member.getSelectedItemIndex()])total+=odds(id);
            text(g,"Weight",16,377,72,29,14,gold,true);
            text(g,members.size()?Str(100.*weight.getValue()/total,1)+"%":Str("-"),346,377,83,29,17,mint,true);
            text(g,"Heat lab  /  Weighted uses these odds",607,377,294,29,14,white,true);
            text(g,phrases?"Select a row to adjust its weight. Remove unassigns only this layer. Play primaries restores the canonical mix.":"Add and Set primary use the Library selection. Remove and Apply weight use the slot member. Play mix uses primaries.",16,407,887,21,13,muted);
        }
    } canon{*this};
    #include "SamuraiHeatLab.inc"
    #include "SamuraiSong.inc"
    #include "SamuraiStudio.inc"
    #include "SamuraiWorkspace.inc"
    #include "SamuraiHelp.inc"
    void jump(Str target,int i) {
        for(auto& n:tree.nodes)if(n.id==target)i=juce::jlimit(0,n.count-1,i);
        if(target!=round){tree.pendingRound=target;tree.pendingIndex=i;}
        else sourceTake.setSelectedId(i+1,juce::dontSendNotification);
        send("Jump "+target+" "+Str::charToString('A'+i));
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if(page!=1 || e.y<207 || e.y>292 || e.x<22 || e.x>=934)return;
        int i=(e.x-22)/mixWidth();
        int dx=e.x-22-i*mixWidth()-61;
        if(dx<0 || dx>mixWaveWidth())return;
        if(mixFirst()+i>=takeCount)return;
        tree.picked.clear();showMix(mixFirst()+i);
        send("Seek "+sourceTake.getText()+" "+Str(juce::jlimit(0.f,.999f,float(dx)/mixWaveWidth()),6));
    }

    bool refreshLibrary() {
        auto file=root.getChildFile("state.json");
        auto stamp=file.getLastModificationTime();
        if (stamp==modified) return false;
        auto data=juce::JSON::parse(file);
        if (!data.isObject()) return false;
        modified=stamp;
        bool switched=round!=data["current"].toString();
        round=data["current"].toString();
        const auto& model=data["rounds"][juce::Identifier(round)];
        sectionTarget=model.hasProperty("section")?model["section"].toString():Str("Low");
        if(switched)heat.setValue(model.hasProperty("heat")?int(model["heat"]):25,juce::dontSendNotification);
        if(auto* options=model["options"].getDynamicObject())takeCount=juce::jlimit(1,maxTakes,options->getProperties().size());
        int desired=juce::jlimit(1,takeCount,sourceTake.getSelectedId());
        if(tree.lastRound.isEmpty() && data["history"].size()){
            auto last=data["history"][data["history"].size()-1];
            if(last["round"].toString()==round && last["action"].toString()=="Combine"){
                tree.feedback.setText(last["notes"].toString());
                styleDrafts.set(round,last["style"].toString());
                if(auto* refs=last["references"].getArray())for(auto& ref:*refs){
                    auto token=ref.toString();
                    if(&ref==refs->begin() && token.startsWith(round+":")){
                        int i=labels.indexOf(token.getLastCharacters(1));
                        if(i>=0 && i<takeCount)desired=i+1;
                    }else tree.refs.addIfNotAlreadyThere(token);
                }
            }
        }
        if(tree.pendingRound==round)desired=tree.pendingIndex+1;
        sourceTake.clear(juce::dontSendNotification);
        int labMode=lab.source.getSelectedId();
        lab.source.clear(juce::dontSendNotification);
        for(int i=1;i<=takeCount;++i){
            auto l=Str::charToString('A'+i-1);
            sourceTake.addItem(l,i);lab.source.addItem("Sketch "+l,i);
        }
        lab.source.addItem("Primary",101);lab.source.addItem("Weighted",102);lab.source.addItem("Score stems",103);
        lab.source.setSelectedId(labMode>100?labMode:desired,juce::dontSendNotification);
        sourceTake.setSelectedId(desired,juce::dontSendNotification);
        if(tree.lastRound!=round){
            if(tree.lastRound.isNotEmpty())creativeDrafts.set(tree.lastRound,juce::JSON::toString(creativeSettings()));
            loadCreative(creativeDrafts.containsKey(round)?juce::JSON::parse(creativeDrafts[round]):model["creative"]);
            if(tree.lastRound.isNotEmpty())styleDrafts.set(tree.lastRound,direction.getText());
            direction.setText(styleDrafts.getValue(round,model["style"].toString()),false);
        }
        roundNames.clear();
        roundPicker.clear(juce::dontSendNotification);
        if(auto* rounds=data["rounds"].getDynamicObject())
            for(auto& r:rounds->getProperties()){
                roundNames.add(r.name.toString());
                roundPicker.addItem("R"+r.name.toString()+"  /  "+(r.value.hasProperty("section")?r.value["section"]:r.value["focus"]).toString(),roundNames.size());
            }
        roundPicker.setSelectedItemIndex(roundNames.indexOf(round),juce::dontSendNotification);
        tree.rebuild(data);
        if(tree.pendingRound==round){
            sourceTake.setSelectedId(desired,juce::dontSendNotification);
            tree.pendingRound.clear();
            auto op=tree.pendingOp;tree.pendingOp.clear();
            if(op.isNotEmpty())perform(op);
        }
        canon.refresh(data);
        if(switched && canon.names.contains(sectionTarget)){
            canon.section.setSelectedItemIndex(canon.names.indexOf(sectionTarget),juce::dontSendNotification);
            canon.select(0,heat.getValue()<30?0:heat.getValue()<65?1:2,false);
        }
        auto old=ids[variation.getSelectedItemIndex()];
        variation.clear(juce::dontSendNotification);
        ids.clear();
        deleted.clear();
        count=approvedCount=0;
        for(auto& v:approvedTake)v=false;
        if (auto* list=data["variations"].getArray()) {
            for(auto& v:*list) {
                bool gone=bool(v["deleted"]), ok=bool(v["approved"]);
                if (!gone) {
                    ++count;
                    if (ok) ++approvedCount;
                    if (ok && v["round"].toString()==round) {
                        int i=Str("ABCDEFGHIJKL").indexOf(v["letter"].toString());
                        if(i>=0 && i<maxTakes) approvedTake[i]=true;
                    }
                }
                ids.add(v["id"].toString());
                deleted.add(gone);
                variation.addItem((gone ? Str("Trash  /  ") : ok ? Str("Approved  /  ") : Str("Draft  /  "))
                                   + v["name"].toString(),ids.size());
            }
        }
        int idx=ids.indexOf(data["history"].getArray() && data["history"].size()>0
                            ? data["history"][data["history"].size()-1]["variation"].toString() : old);
        auto last=data["history"].size()?data["history"][data["history"].size()-1]["action"].toString():Str();
        if(idx<0 || last.startsWith("Canon "))idx=ids.indexOf(old);
        variation.setSelectedItemIndex(idx<0 ? ids.size()-1 : idx,juce::dontSendNotification);
        if(!last.startsWith("Canon "))variationName.clear();
        return true;
    }
    Key* scopeTabs[3]{};
    int scopeMode=0,audioScope=0,heatCount=0;
    std::array<float,64> heldPeaks{};
    std::array<float,185> heatTrace{};
    void selectScope(int mode){
        scopeMode=mode;
        if(mode<2)audioScope=mode;
        for(int i=0;i<3;++i){scopeTabs[i]->lit=i==mode;scopeTabs[i]->repaint();}
        repaint();
    }
    void glow(juce::Graphics& g,const juce::Path& path,C ink){
        for(float width:{8.f,4.f,1.35f}){
            g.setColour(ink.withAlpha(width>5?.07f:width>2?.18f:.96f));
            g.strokePath(path,juce::PathStrokeType(width,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
        }
    }
    void drawStereo(juce::Graphics& g){
        const auto mint=accent(2),blue=accent(3),dim=C(0xffa4b4c7);
        text(g,"L   /   R      /      21 ms",348,69,258,21,13,dim,true);
        g.setColour(C(0xff273443));
        for(int x=55;x<419;x+=36)g.drawVerticalLine(x,98,182);
        float peak=.08f;
        for(int i=0;i<512;++i)peak=juce::jmax(peak,std::abs(meters[1064+i]));
        for(int j=0;j<2;++j){
            auto ink=j?blue:mint;
            float y=117.f+43*j;
            text(g,j?"R":"L",35,int(y)-10,20,20,14,ink,true);
            g.setColour(ink.withAlpha(.24f));g.drawHorizontalLine(int(y),55,417);
            juce::Path path;
            for(int i=0;i<256;++i){
                float x=55+i*1.41f,v=y-18*meters[1064+2*i+j]/peak;
                if(i==0)path.startNewSubPath(x,v);else path.lineTo(x,v);
            }
            glow(g,path,ink);
        }
        float balance=meters[1591],side=meters[1590];
        for(int j=0;j<2;++j){
            int y=98+43*j;
            Str label=j?Str("BALANCE"):Str("SIDE ENERGY");
            Str value=j?(std::abs(balance)<.01f?Str("Centre"):Str(balance<0?"L  ":"R  ")+Str(juce::roundToInt(std::abs(balance)*100))+"%"):Str(juce::roundToInt(side*100))+"%";
            text(g,label,435,y,131,19,12,dim,true);
            text(g,value,554,y,76,19,13,j?mint:blue,true,juce::Justification::centredRight);
            for(int i=0;i<39;++i){
                bool lit=j?(i>=19+juce::jmin(0.f,19*balance)&&i<=19+juce::jmax(0.f,19*balance)):i<39*side;
                g.setColour(lit?(j?mint:blue):C(0xff2b3646));ruin::fillRoundedRectangle(g, 436.f+i*5,y+23.f,3,10,1);
            }
        }
    }
    void drawRoute(juce::Graphics& g){
        auto mint=accent(2),gold=accent(4),dim=C(0xffabbcce),iris=accent(3);
        bool run=active()==-4 && meters[1585]>0;
        float elapsed=run?meters[1583]:0,at=run?meters[1584]:0,bar=meters[1585];
        float remaining=juce::jmax(0.f,(at-elapsed)*bar);
        Str label=meters[1589]>0?Str("RINGING    ")+Str(meters[1588],2)+" s   /   "+Str(int(meters[1589]))+(meters[1589]==1?" tail":" tails"):
            run?Str("EXIT    ")+Str(remaining,2)+" s    /    "+Str(meters[1586],2)+" s tail":Str("Run a section in Heat Lab");
        text(g,label,346,68,290,22,13,meters[1589]>0?iris:dim,true,juce::Justification::centredRight);
        // Beat phase comes from rendered samples. No animation advances on pause.
        float beat=4*elapsed;
        for(int i=0;i<4;++i){
            auto col=i?mint:gold;
            bool on=run && int(beat)%4==i;
            float x=36+i*20.f;
            if(on){g.setColour(col.withAlpha(.14f));g.fillEllipse(x-4,95,19,19);}
            g.setColour(on?col:C(0xff394957));g.fillEllipse(x,99,11,11);
        }
        text(g,run?"BAR  "+Str(1+int(elapsed))+"   /   "+Str(int(at)):Str("BAR GRID"),129,93,150,22,13,mint,true);
        text(g,"HEAT   "+Str(int(run?meters[1582]:heat.getValue()))+"%",449,94,177,21,13,gold,true,juce::Justification::centredRight);
        int bars=juce::jlimit(1,32,int(at>0?at:4));
        float step=365.f/bars;
        for(int i=0;i<bars;++i){
            float left=37.f+i*step;
            g.setColour(C(0xff223541));ruin::fillRoundedRectangle(g, left,122,step-3,26,3);
            float depth=juce::jlimit(0.f,1.f,elapsed-i);
            if(depth>0){
                g.setGradientFill(juce::ColourGradient(mint.withAlpha(.24f),left,148,mint,left+step,122,false));
                ruin::fillRoundedRectangle(g, left,122,(step-3)*depth,26,3);
            }
            g.setColour(C(0x64101a23));
            for(int q=1;q<4;++q)g.drawVerticalLine(int(left+q*step/4),124,146);
        }
        float playhead=37+365*juce::jlimit(0.f,1.f,elapsed/bars);
        g.setColour(gold);ruin::fillRoundedRectangle(g, playhead,119,2,32,1);
        if(meters[1588]>0){
            float length=juce::jmin(365.f,365*meters[1588]/(bar>0?bar*bars:4.f));
            g.setGradientFill(juce::ColourGradient(iris,37,0,iris.withAlpha(.1f),37+length,0,false));
            ruin::fillRoundedRectangle(g, 37,152,length,4,2);
        }
        text(g,run?lab.info["now"].toString():lab.selected,37,161,160,22,14,mint,true);
        text(g,run?"NEXT   /   "+lab.info["next"].toString():Str("Waiting for playback"),180,161,222,22,13,dim,true,juce::Justification::centredRight);
        g.setColour(C(0xff192535));ruin::fillRoundedRectangle(g, 427,119,200,61,5);
        for(float t:{30.f,65.f}){
            g.setColour(gold.withAlpha(.26f));g.drawHorizontalLine(int(175-t*.5f),432,622);
        }
        if(heatCount>1){
            juce::Path line;
            for(int i=185-heatCount;i<185;++i){
                float x=436.f+i,y=175-heatTrace[i]*.5f;
                if(i==185-heatCount)line.startNewSubPath(x,y);else line.lineTo(x,y);
            }
            auto fill=line;fill.lineTo(620,178);fill.lineTo(621-heatCount,178);fill.closeSubPath();
            g.setGradientFill(juce::ColourGradient(gold.withAlpha(.45f),0,120,gold.withAlpha(.01f),0,178,false));
            g.fillPath(fill);glow(g,line,gold);
        }else text(g,"Live heat history",440,134,175,30,14,dim);
    }
    void updateSpectrum() {
        if(!active()){heldPeaks.fill(0);heatCount=0;}

        if (lastFrame==meters[1577] || !playing()) return;
        lastFrame=meters[1577];
        if(active()==-4){
            std::move(heatTrace.begin()+1,heatTrace.end(),heatTrace.begin());
            heatTrace.back()=meters[1582];heatCount=juce::jmin(185,heatCount+1);
        }else heatCount=0;
        for(int i=0;i<64;++i)heldPeaks[i]=juce::jmax(meters[10+i],heldPeaks[i]-.012f);
        history.moveImageSection(0,0,1,0,215,64);
        juce::Image::BitmapData pixels(history,juce::Image::BitmapData::readWrite);
        for(int k=0;k<64;++k) {
            float z=juce::jlimit(0.f,1.f,meters[1000+k]*1.22f);
            auto col=z<.45f ? C(0xff101522).interpolatedWith(C(0xff534e9a),z/.45f)
                    : z<.75f ? C(0xff534e9a).interpolatedWith(accent(2),(z-.45f)/.3f)
                              : accent(2).interpolatedWith(C(0xffffd593),(z-.75f)*4.f);
            pixels.setPixelColour(215,63-k,col);
        }
    }
    int active() const {
        int code=int(meters[0]);
        return code==16?-16:code>6?code-3:code>=4?-code:code;
    }
    bool playing() const { return active() && meters[1] == 0; }
    int serial = 0;
    void send(const juce::String& action,Str target={},juce::var sessionOptions={}) {
        juce::DynamicObject::Ptr msg = new juce::DynamicObject();
        msg->setProperty("action",action);
        if(sessionOptions.isObject())msg->setProperty("session",sessionOptions);
        msg->setProperty("studioText",studio.note.getText());
        msg->setProperty("count",howMany.getSelectedId());
        msg->setProperty("style",direction.getText());
        msg->setProperty("creative",creativeSettings());
        juce::Array<juce::var> refs;
        for(auto& ref:tree.refs)refs.add(ref);
        msg->setProperty("references",juce::var(refs));
        msg->setProperty("trackId",trackId);
        msg->setProperty("identity",target.isNotEmpty()?target:ids[variation.getSelectedItemIndex()]);
        msg->setProperty("name",page==3 && !basic?variationName.getText():Str());
        msg->setProperty("focus",axis.getText());
        msg->setProperty("expected",round);
        msg->setProperty("base",sourceTake.getText());
        msg->setProperty("closeAmount",int(depthB.getValue()));
        msg->setProperty("wildAmount",int(depthC.getValue()));
        msg->setProperty("notes",tree.feedback.getText());
        msg->setProperty("picks",song.picked());
        msg->setProperty("heat",page==2?lab.fader.getValue():page==3?canon.heatControl.getValue():heat.getValue());
        auto temp = mailbox.getChildFile("pending");
        if (!temp.replaceWithText(juce::JSON::toString(juce::var(msg.get()))) ||
            !temp.moveFileTo(mailbox.getChildFile(juce::String(++serial).paddedLeft('0', 8) + ".json")))
            status.setText("Cannot write audition command", juce::dontSendNotification);
    }
    void openTake(Str letter) {
        auto state = juce::JSON::parse(root.getChildFile("state.json"));
        if (round!=state["current"].toString() || busy) return;
        auto file = root.getChildFile("rounds").getChildFile(round)
                        .getChildFile(letter).getChildFile("Low.mgd");
        auto packaged=file.getParentDirectory().getChildFile("Low").getChildFile("Low.mgd");
        if (packaged.existsAsFile()) file=packaged;
        if (!file.existsAsFile()) {
            status.setText("Editable project unavailable", juce::dontSendNotification);
            return;
        }
        send("Monitor "+letter);
        for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
            if (auto* main = dynamic_cast<MainWindow*>(juce::TopLevelWindow::getTopLevelWindow(i))) {
                main->toFront(true);
                main->openProjectFile(file);
                return;
            }
    }
    Key* key(Str action, Str label, G icon, int x, int y, int width, int h = 34) {
        auto* b = keys.add(new Key(action, label, icon));
        b->setBounds(x,y,width,h);

        b->onClick=[this,action]{perform(action);};
        addAndMakeVisible(b);
        return b;
    }
    Str lastRevision, publishedRevision, lastEditorPath;
    juce::uint32 changedAt=0;
    int snapshotIndex=0;
    void observeProject(bool force=false) {
        auto& pm=ProjectManager::getInstance();
        auto file=pm.getCurrentProjectFile();
        auto directory=file.getParentDirectory();
        if(directory.getFileName()=="Low") directory=directory.getParentDirectory();
        bool ours=directory.getParentDirectory()==root.getChildFile("rounds").getChildFile(round)
            && directory.getFileName().length()==1 && labels.substring(0,takeCount).contains(directory.getFileName())
            && file.getFileName()=="Low.mgd";
        auto revision=ours && pm.isDirty() ? file.getFullPathName()+"#"+Str(pm.getCurrentProjectInfo().lastModified.toMilliseconds()) : Str();
        auto now=juce::Time::getMillisecondCounter();
        if (revision!=lastRevision || lastEditorPath!=file.getFullPathName()) {
            lastEditorPath=file.getFullPathName();
            lastRevision=revision;
            changedAt=now;
            if(ours && tree.picked.isEmpty() && !active() && !lastEditorPath.isEmpty() && page<=1)
                sourceTake.setSelectedId(int(directory.getFileName().getLastCharacter())-'A'+1,juce::dontSendNotification);
        }
        // About a second of quiet, so a preview does not capture every plugin mid-gesture.
        if(revision==publishedRevision || (!force && revision.isNotEmpty() && now-changedAt<1000))return;
        if(revision.isEmpty()){
            if(publishSource({}))publishedRevision=revision;
            return;
        }
        // A forced preview precedes a command that plays it, so it is written before returning.
        if(force){joinPreviewThread();previewWriting_=false;}
        // Realtime asks the OS, so it also sees a button held in a plugin's own window.
        else if(previewWriting_ || juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())return;
        // Serialize the same live device state as Save, without touching the clean flag,
        // undo history, recovery snapshots, or the user's project file.
        if(pm.onBeforeSave)pm.onBeforeSave();
        const int index=++snapshotIndex;
        auto snap=mailbox.getChildFile("preview-"+Str(index)+".mgd");
        auto payload=round+"/"+directory.getFileName()+"/"+snap.getFileName();
        juce::var json;
        try{json=ProjectSerializer::serializeProject(pm.getCurrentProjectInfo(),snap);}catch(...){}
        if(force || !json.isObject()){
            Str error;
            finishPreview(json.isObject() && ProjectSerializer::writeProjectJson(snap,json,1,error),index,revision,payload,snap);
            return;
        }
        // Only the capture stays on the message thread; encoding and writing go to the worker.
        joinPreviewThread();
        previewWriting_=true;
        previewThread_=std::thread([json=json.clone(),snap,index,revision,payload,
                                    safe=juce::Component::SafePointer<SamuraiPanel>(this)]() mutable {
            Str error;
            const bool written=ProjectSerializer::writeProjectJson(snap,json,1,error);
            json=juce::var();
            juce::MessageManager::callAsync([=]{
                if(safe)safe->finishPreview(written,index,revision,payload,snap);
            });
        });
    }
    std::thread previewThread_;
    std::atomic<bool> previewWriting_{false};
    void joinPreviewThread(){
        if(previewThread_.joinable())previewThread_.join();
    }
    bool publishSource(const Str& payload){
        auto tmp=mailbox.getChildFile("source.next");
        return tmp.replaceWithText(payload.isEmpty()?Str("saved"):payload) && tmp.moveFileTo(mailbox.getChildFile("source"));
    }
    // Publishes a written preview unless a newer edit, preview or project has replaced it.
    void finishPreview(bool written,int index,const Str& revision,const Str& payload,const juce::File& snap){
        if(index!=snapshotIndex){snap.deleteFile();return;}
        previewWriting_=false;
        joinPreviewThread();
        if(written && revision!=lastRevision){snap.deleteFile();return;}
        // Old previews are left to player.py, which spares the live one and anything under 20 s old.
        if(!written || !publishSource(payload)){
            snap.deleteFile();
            status.setText("Live preview failed. Save the project to retry.",juce::dontSendNotification);
            changedAt=juce::Time::getMillisecondCounter();
            return;
        }
        publishedRevision=revision;
    }
    void timerCallback() override {
        updateHelp();
        auto raw = mailbox.getChildFile("meters.bin").createInputStream();
        if (raw && raw->getTotalLength() == sizeof(meters))
            raw->read(meters.data(), static_cast<int>(sizeof(meters)));
        updateSpectrum();
        if (++poll%(timerHz/5)==0) {
            loadTrack();
            studio.poll();
            // Cleared before reading, so a later touch from the player waits for the next poll.
            auto updated=mailbox.getChildFile("updated");
            const bool flagged=updated.existsAsFile();
            if(flagged)updated.deleteFile();
            const bool rebuilt=refreshLibrary();
            if(lab.isVisible())lab.update();
            if(song.isVisible())song.update();
            if(tree.isVisible()){
                tree.advice=juce::JSON::parse(mailbox.getChildFile("advice.data"));
                tree.update();
            }
            observeProject();
            lanes.refresh();
            auto exported=mailbox.getChildFile("exported");
            if(exported.existsAsFile()) {
                auto path=exported.loadFileAsString().trim();
                if(juce::File::isAbsolutePath(path)) {
                    juce::File wave(path);
                    if(wave.getParentDirectory()==root.getChildFile("exports") && wave.hasFileExtension("wav") && wave.existsAsFile())
                        wave.revealToUser();
                }
                exported.deleteFile();
            }
            if(flagged && !rebuilt)tree.rebuild(juce::JSON::parse(root.getChildFile("state.json")));
            busy=mailbox.getChildFile("busy").existsAsFile();
            auto job=mailbox.getChildFile("incoming.data");
            tree.incoming=job.existsAsFile()?juce::JSON::parse(job):juce::var();
            syncWorkspace();
            soundtrack.setEnabled(!busy);
            const auto statusText = mailbox.getChildFile("status").loadFileAsString();
            if (statusText != lastStatus) {
                lastStatus = statusText;
                auto lines = juce::StringArray::fromLines(statusText);
                focus.setText(lines[0].upToFirstOccurrenceOf("    /    Round",false,false),
                              juce::dontSendNotification);
                status.setText(lines[1], juce::dontSendNotification);
            }
        }
        transport->setSymbol(playing() ? G::pause : G::play, playing()?Str("Pause"):active()?Str("Resume"):page==4?Str("Listen"):page==5?Str("Play song"):page==2?Str("Run"):page==3?Str("Play mix"):tree.picked.isNotEmpty()?Str("Preview"):"Play "+sourceTake.getText());
        transport->tint = playing()?accent(2):C(0xffe2eaf1);
        for (int i=0; i<3; ++i) {
            tracks[i]->tint=accent(mixFirst()+i+1);
            tracks[i]->lit = active()==mixFirst()+i+1;
            tracks[i]->setSymbol(tracks[i]->lit && playing() ? G::pause : G::play, "");
        }
        for (auto* b : keys) {
            if (b->getName()=="Slow motion") b->lit=meters[4]>0;
            if (b->getName()=="Context") b->lit=meters[1593]>0;
            if (b->getName()=="Song 1/2") b->caption=meters[5]>0 ? "Song 2" : "Song 1";
            if (b->getName()=="Original / edit") b->caption="Full MAGDA mix";

        }
        if (!player->isRunning()) {
            stopTimer();
            auto log = mailbox.getChildFile("player.log").loadFileAsString().getLastCharacters(2048).trim();
            status.setText("Player stopped. " + log.getLastCharacters(160), juce::dontSendNotification);
        } else if (const int hz = active() ? 30 : 10; hz != timerHz) {
            timerHz = hz;
            startTimerHz(hz);
        }
        // Tree::paint sets hit-test and hover-preview state, so any mouse change still repaints.
        auto look = lookSignature();
        // meters[1577] is the analyzer's frame counter: it ticks on silence too and paint() never reads it.
        constexpr size_t frame = 1577;
        const bool metersMoved = std::memcmp(meters.data(), paintedMeters.data(), frame * sizeof(float)) != 0
            || std::memcmp(meters.data() + frame + 1, paintedMeters.data() + frame + 1, (meters.size() - frame - 1) * sizeof(float)) != 0;
        if (metersMoved || look != paintedLook || playing() || tree.incoming.isObject()
            || ++idleTicks >= timerHz) {
            paintedMeters = meters;
            paintedLook = look;
            idleTicks = 0;
            repaint();
        }
    }
    int timerHz = 30, idleTicks = 0;
    std::array<float,1600> paintedMeters{};
    Str paintedLook;
    // Everything timerCallback and the 5 Hz poll change that paint() or a Key draws.
    Str lookSignature() {
        auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        bool tip = hovered.body.isNotEmpty() && juce::Time::getMillisecondCounter() - helpSince >= 440;
        Str s;
        s << page << '|' << scopeMode << '|' << int(basic) << '|' << int(busy) << '|' << round << '|' << takeCount
          << '|' << expanded << '|' << trackId << '|' << tempoText << '|' << modified.toMilliseconds() << '|' << studio.stamp.toMilliseconds()
          << '|' << sourceTake.getSelectedId() << '|' << heat.getValue() << '|' << depthB.getValue()
          << '|' << depthC.getValue() << '|' << axis.getSelectedId() << '|' << howMany.getSelectedId()
          << '|' << variation.getSelectedItemIndex() << '|' << lab.selected << '|' << song.selected
          << '|' << lastStatus << '|' << tree.picked << '|' << int(tree.incoming.isObject())
          << '|' << int(tree.advice.isObject()) << '|' << hovered.title << hovered.kind << hovered.body.hashCode64()
          << int(tip) << '|' << getMouseXYRelative().toString()
          << '|' << (juce::int64) (juce::pointer_sized_int) mouse.getComponentUnderMouse()
          << '|' << mouse.getLastMouseDownTime().toMilliseconds() << int(mouse.isDragging());
        for (auto* k : keys)
            s << '|' << k->caption << int(k->lit) << (juce::int64) k->tint.getARGB() << int(k->glyph);
        return s;
    }
  public:
    void paint(juce::Graphics& g) override {
        const C bg(0xff10141d), paper(0xfffaf3e5), muted(0xffb4c1bf), panel(0xff191f2b);
        auto hue=accent(active()?active():page<=1?sourceTake.getSelectedId():2);
        g.drawImageAt(face,0,0);
        g.setColour(accent(1));
        g.fillEllipse(23.f,15.f,36.f,36.f);
        g.setColour(bg);
        for (int j=0;j<4;++j) g.fillRect(22,34+5*j,40,1+j);
        text(g,"SAMURAI",70,9,135,29,24,paper,true);
        text(g,"O S T    M A K E R",72,34,140,17,12,C(0xffffc582),true);
        g.setColour(panel);

        if(scopeMode==0){
            text(g,"SPECTRUM    /    SPECTROGRAM    /    PHASE",341,69,301,20,12,muted,true);
        }else if(scopeMode==1)drawStereo(g);
        else drawRoute(g);
        text(g,"L",654,73,14,15,11,muted,true);
        text(g,"R",675,73,14,15,11,muted,true);
        if(scopeMode==0){
        for (int j=0;j<4;++j) {
            g.setColour(C(0xff2c3442));
            g.drawHorizontalLine(97+j*23,38,237);
            text(g,Str(-20*j),240,89+j*23,26,16,11,muted);
        }
        for (int j=0;j<64;++j) {
            float h=juce::jmax(1.5f,meters[10+j]*75.f);
            float x=38.f+3.1f*j;
            g.setGradientFill(juce::ColourGradient(hue,x,91,hue.withAlpha(.37f),x,168,false));
            ruin::fillRoundedRectangle(g, x,166-h,2.35f,h,1.f);
            if(heldPeaks[j]>.04f){g.setColour(accent(4));g.fillRect(x,165-75*heldPeaks[j],2.35f,1.3f);}
        }
        }
        for (int j=0;j<2;++j)
            for (int k=0;k<18;++k) {
                g.setColour(meters[7+j]*18>k ? (k>=16 ? accent(1) : accent(2)) : C(0xff333d4e));
                g.fillRect(653+21*j,163-k*4,13,3);
            }
        if(scopeMode==0){
        const char* hz[]={"30","100","300","1k","3k","10k","Hz"};
        int xs[]={38,68,100,139,169,200,226};
        for(int j=0;j<7;++j) text(g,hz[j],xs[j],170,35,17,12,muted);

        g.drawImage(history,274,94,216,73,0,0,216,64);
        text(g,"30 Hz",274,170,60,17,12,muted);
        text(g,"19.5 kHz",344,170,70,17,11,muted);
        text(g,"TIME  >",435,170,60,17,11,muted);

        g.setColour(C(0xff3b4959));
        g.drawEllipse(537,92,76,76,1.f);
        g.drawLine(548,103,602,157);
        g.drawLine(548,157,602,103);
        g.drawVerticalLine(575,92,168);
        text(g,"L",525,94,14,16,11,muted);
        text(g,"R",616,94,14,16,11,muted);
        juce::Path trace;
        for(int i=0;i<256;++i) {
            float left=meters[1064+2*i],right=meters[1065+2*i];
            float x=(right-left)*50, y=-(right+left)*50;
            float norm=juce::jmax(1.f,std::sqrt(x*x+y*y)/38.f);
            if(!i) trace.startNewSubPath(575+x/norm,130+y/norm);
            else trace.lineTo(575+x/norm,130+y/norm);
        }
        g.setColour(accent(2).withAlpha(.82f));
        glow(g,trace,accent(2));
        text(g,"CORR   "+Str(meters[1576],2),541,170,96,17,12,meters[1576]<0 ? accent(1) : muted);
        }
        g.setColour(panel);


        auto context=page==5?Str("SONG"):page==2?Str(meters[5]>0?"SONG 2":"SONG 1"):page==3?Str("CANON"):
            page==0 && tree.picked.isNotEmpty()?Str("SNAPSHOT"):"R"+round+"  /  "+sourceTake.getText();
        text(g,"ACTIVE SOUNDTRACK",724,3,110,19,12,accent(2),true);
        text(g,context,833,3,89,19,12,C(0xffffc586),true,juce::Justification::centredRight);
        if(!studioHeat.isVisible() && tree.incoming.isObject()){
            // Background renders report here on every page, in place of tempo and key.
            float fraction=juce::jlimit(0.f,1.f,float(tree.incoming["fraction"]));
            int left=int(tree.incoming["left"]),queued=int(tree.incoming["queued"]);
            text(g,"RENDERING   "+Str(juce::roundToInt(100*fraction))+"%",929,12,133,18,12,C(0xffffbd75),true,juce::Justification::centred);
            text(g,(left>=0?Tree::clock(left)+" left":Tree::clock(int(tree.incoming["elapsed"]))+" so far")+(queued?"   +"+Str(queued)+" queued":Str()),929,28,133,16,11,muted,true,juce::Justification::centred);
            g.setColour(C(0xff34485d));ruin::fillRoundedRectangle(g, 939.f,47.f,113.f,2.f,1);
            g.setColour(accent(2));ruin::fillRoundedRectangle(g, 939.f,47.f,113.f*fraction,2.f,1);
        }
        else if(!studioHeat.isVisible())text(g,tempoText,929,12,133,39,13,paper,true,juce::Justification::centred);
        else text(g,Str(int(heat.getValue()))+"%",929,12,42,39,13,accent(2),true);
        drawInspector(g);
        auto name=active()==-16?Str("STUDIO"):active()==-6 ? (meters[1580]>0?Str("PHRASE"):Str("PRIMARY")) : active()==-5 ? Str("LIBRARY") : active()==-4 ? (song.live()?Str("SONG"):Str("HEAT LAB")) : active() ? "R"+round+"  "+Str::charToString('A'+active()-1) :
            page==4?Str("STUDIO"):page==5?"START   /   "+song.selected:page==3?canon.current()+"    /    "+Str(int(heat.getValue()))+"% HEAT":page==2?"START   /   "+lab.selected:tree.picked.isNotEmpty()?Str("SNAPSHOT"):"R"+round+"    /    TAKE "+sourceTake.getText();
        if(active()>0 && meters[1579]>0)name+="  FULL";
        else if(active() && (meters[6]>0 || meters[1578]!=-1))name+="  SOLO";
        text(g,name+(meters[1592]>0 && playing() ? "   /   LEAD-IN" : playing() ? "   /   PLAYING" : active() ? "   /   PAUSED" : ""),714,75,200,19,13,hue,true);

        text(g,Str(meters[2],2)+" s",714,94,111,39,28,C(0xffa5f2d0),true);
        text(g,"/  "+Str(meters[3],2)+" s",824,99,104,30,15,muted);
        if(active() && meters[3]>0){
            g.setColour(C(0xff33404e));ruin::fillRoundedRectangle(g, 715.f,131.f,209.f,2.f,1);
            g.setColour(hue);ruin::fillRoundedRectangle(g, 715.f,131.f,209.f*juce::jlimit(0.f,1.f,meters[2]/meters[3]),2.f,1);
        }
        if(page==1)drawMix(g);
    }
    bool renderLayouts(){
        // Offscreen components must be visible for JUCE mouse hit testing.
        setVisible(true);
        auto covered=[](const auto& buttons){
            for(auto* k:buttons)if(buttonHelp(k->getName()).body.isEmpty())return false;
            return true;
        };
        if(!covered(keys)||!covered(tree.actions)||!covered(lab.buttons)||!covered(canon.buttons))return false;
        auto out=home.getChildFile("screenshots/workspaces");
        if(out.createDirectory().failed())return false;
        auto path=root.getChildFile("rounds").getChildFile(round);
        for(int i=0;i<3;++i){
            auto f=path.getChildFile(Str::charToString('A'+i)).getChildFile("lanes.json");
            auto wave=juce::JSON::parse(f)["overview"];
            if(wave.size())for(int j=0;j<300;++j)meters[100+300*i+j]=float(wave[j*wave.size()/300]);
        }

        meters[3]=float(960./juce::jmax(1,int(juce::JSON::parse(root.getChildFile("state.json"))["tempo"])));
        meters[1578]=-1;
        sourceTake.setSelectedId(takeCount,juce::dontSendNotification);
        for(int i=0;i<5;++i){
            canon.phrases=i==4;showPage(juce::jmin(i,3));
            status.setText(i==0?"Choose a waveform to listen. Double-click to mix.":i==1?"Click a waveform to seek. Drag the ends of a heat range to change when an instrument enters.":i==2?"Choose a source and a start section to rehearse.":"Choose a layer and heat band. Open Phrases to compare alternates.",juce::dontSendNotification);
            transport->setSymbol(G::play,i>=3?Str("Play mix"):i==2?Str("Run"):"Play "+sourceTake.getText());
            if(i==0 && (howMany.getSelectedId()!=3 || !direction.isVisible() || !tree.actions[2]->isVisible()))return false;
            if(i==0){
                // A typed note offers Revise beside the note; clearing it gives the room back.
                tree.feedback.setText("Tighter drums",false);tree.update();
                if(!tree.actions[8]->isVisible() || tree.feedback.getWidth()!=398)return false;
                auto noted=createComponentSnapshot(getLocalBounds(),true,1.f);
                juce::FileOutputStream file(out.getChildFile("revise.png"));
                if(!file.openedOk()||!file.setPosition(0)||file.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(noted,file))return false;
                tree.feedback.setText({},false);tree.update();
                if(tree.actions[8]->isVisible() || tree.feedback.getWidth()!=518)return false;
            }
            if(i==0){
                session.open(false);
                if(session.create.isEnabled() || session.ratings.lit || session.targets.lit)return false;
                session.title.setText("Moonlit crossing",false);
                session.source.setSelectedId(3,juce::dontSendNotification);session.update();
                if(!session.create.isEnabled())return false;
                auto dialog=createComponentSnapshot(getLocalBounds(),true,1.f);
                session.setVisible(false);
                juce::FileOutputStream output(out.getChildFile("session.png"));
                if(!output.openedOk()||!output.setPosition(0)||output.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(dialog,output))return false;
                {
                    auto previous=creativeSettings();
                    ArrangementEditor editor(*this);
                    editor.genreBox.setText("Nu metal",juce::dontSendNotification);
                    editor.knobs[0].setValue(80,juce::dontSendNotification);
                    editor.knobs[1].setValue(50,juce::dontSendNotification);
                    editor.knobs[2].setValue(100,juce::dontSendNotification);
                    editor.save();
                    if(genre!="Nu metal" || complexity!=80 || growth!=50 || discovery!=100)return false;
                    editor.setTopLeftPosition(736,215);
                    addAndMakeVisible(editor);
                    auto panelShot=createComponentSnapshot(getLocalBounds(),true,1.f);
                    removeChildComponent(&editor);
                    loadCreative(previous);
                    juce::FileOutputStream file(out.getChildFile("arrangement.png"));
                    if(!file.openedOk()||!file.setPosition(0)||file.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(panelShot,file))return false;
                }
                auto original=tree.origin;
                auto originalZoom=tree.zoom;
                tree.incoming=juce::JSON::parse(R"({"section":"High","heat":90,"depths":[20,50,80],"waves":[[0.36,0.8,0.53,0.7]],"port":0,"source":"Take A","fraction":0.45,"left":95,"elapsed":40,"queued":1,"pending":[{"port":1,"section":"Mid","heat":50,"depths":[20,80]}],"stage":"Writing and rendering take B"})");
                tree.incoming.getDynamicObject()->setProperty("round",round);
                tree.incoming["waves"].getArray()->set(0,tree.nodes.back().waves[0]);
                tree.incoming.getDynamicObject()->setProperty("parent",round);
                tree.incoming["pending"][0].getDynamicObject()->setProperty("parent",round);
                tree.checkingPreview=true;tree.previewPlaced=false;
                auto incomingImage=createComponentSnapshot(getLocalBounds(),true,1.f);
                tree.checkingPreview=false;tree.incoming=juce::var();
                // A real render may move the camera once. Hover previews below must not.
                tree.origin=original;tree.zoom=originalZoom;tree.steered.clear();tree.shown.clear();
                juce::FileOutputStream pendingImage(out.getChildFile("incoming.png"));
                if(!tree.previewPlaced||!pendingImage.openedOk()||!pendingImage.setPosition(0)||
                   pendingImage.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(incomingImage,pendingImage))return false;
                auto size=tree.nodes.size();
                for(int k:{2,5}){
                    tree.actions[k]->setState(juce::Button::buttonOver);
                    if(tree.previewAction()!=k)return false;
                    tree.checkingPreview=true;tree.previewPlaced=false;
                    auto ghost=createComponentSnapshot(getLocalBounds(),true,1.f);
                    tree.actions[k]->setState(juce::Button::buttonNormal);
                    tree.checkingPreview=false;
                    if(!tree.previewPlaced || tree.origin!=original || tree.nodes.size()!=size || tree.previewAction()!=-1)return false;
                    juce::FileOutputStream preview(out.getChildFile(k==2?"branch.png":"approval.png"));
                    if(!preview.openedOk()||!preview.setPosition(0)||preview.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(ghost,preview))return false;
                }
            }
            if(i==1 && (mixWidth()*(takeCount-mixFirst())!=912 || lanes.letter!=sourceTake.getText() || expanded!=takeCount-1 || !tracks[expanded%3]->isVisible()))return false;
            if(i==3 && canon.buttons[1]->isEnabled()!=assignedBand())return false;
            if(i==4 && canon.buttons[4]->isVisible())return false;
            auto image=createComponentSnapshot(getLocalBounds(),true,1.f);
            if(i==1 || i==2){
                auto savedMeters=meters;
                auto savedInfo=lab.info;
                selectScope(i);
                for(int k=0;k<256;++k){
                    meters[1064+2*k]=.38f*std::sin(.091f*k)+.12f*std::sin(.41f*k);
                    meters[1065+2*k]=.29f*std::sin(.091f*k+.75f)+.16f*std::sin(.36f*k);
                }
                meters[1590]=.24f;meters[1591]=-.12f;
                if(i==2){
                    lab.fader.setValue(78,juce::dontSendNotification);
                    meters[2]=1.667f;meters[0]=4;meters[1582]=78;meters[1583]=.625f;meters[1584]=4;meters[1585]=2.66667f;
                    meters[1586]=3;meters[1588]=1.33f;meters[1589]=1;
                    heatCount=185;
                    for(int k=0;k<185;++k)heatTrace[k]=25+53.f*juce::jlimit(0.f,1.f,(k-58)/72.f)+5*std::sin(k*.17f);
                    lab.info=juce::JSON::parse(R"({"now":"Build","next":"High","why":"Drop","heat":78,"bar":1,"bars":4,"at":4,"source":"C","level":2,"tags":{"Drums":"Sketch C","Bed":"Sketch C","Bass":"Sketch C","Synth":"Sketch C"},"levels":{"Drums":94,"Bed":100,"Bass":80,"Synth":70}})");
                }
                if(i==1){
                    helpPoint=heat.getBounds().getCentre();
                    hovered=helpAt(helpPoint);
                    helpSince=juce::Time::getMillisecondCounter()-900;
                    auto tip=createComponentSnapshot(getLocalBounds(),true,1.f);
                    juce::FileOutputStream fileOut(out.getChildFile("help.png"));
                    if(hovered.body.isEmpty()||!fileOut.openedOk()||!fileOut.setPosition(0)||fileOut.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(tip,fileOut))return false;
                    hovered={};
                }
                auto scope=createComponentSnapshot(getLocalBounds(),true,1.f);
                juce::FileOutputStream output(out.getChildFile(i==1?"stereo.png":"transition.png"));
                if(!output.openedOk()||!output.setPosition(0)||output.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(scope,output))return false;
                if(i==2)lab.fader.setValue(25,juce::dontSendNotification);
                meters=savedMeters;lab.info=savedInfo;heatCount=0;selectScope(0);
            }
            auto file=out.getChildFile(Str(i)+".png");
            juce::FileOutputStream stream(file);
            if(!stream.openedOk() || !stream.setPosition(0) || stream.truncate().failed() ||
               !juce::PNGImageFormat().writeImageToStream(image,stream))return false;
        }
        {
            canon.phrases=false;
            // Sections with their own phrases, one borrowing its ring's, the rest empty.
            juce::Array<juce::var> list;
            for(auto& name:sectionNames){
                auto* item=new juce::DynamicObject();
                int n=name=="Low"?3:name=="Mid"?2:name=="Build"||name=="High"?1:0;
                bool borrows=name=="LowB"||name=="MidB";
                item->setProperty("name",name);
                item->setProperty("via",n?name:borrows?name.dropLastCharacters(1):Str());
                juce::Array<juce::var> options,missing;
                for(int k=0;k<(borrows?(name=="LowB"?3:2):n);++k){
                    auto* o=new juce::DynamicObject();
                    o->setProperty("id",name+Str(k));o->setProperty("name","Variation 0"+Str(k+1)+"  /  01"+Str(k)+" C");
                    o->setProperty("round","01"+Str(k));o->setProperty("letter","C");
                    juce::Array<juce::var> roles,placed;
                    for(auto r:{"Bed","Drums","Bass","Synth"})if(k!=2 || Str(r)!="Synth")roles.add(r);
                    bool guest=name=="Low" && k==2;
                    if(guest)placed.add("Low");
                    o->setProperty("roles",roles);o->setProperty("placed",placed);
                    o->setProperty("made",guest?Str("Mid"):borrows?name.dropLastCharacters(1):name);
                    options.add(juce::var(o));
                }
                if(name=="Low")missing.add("Other");
                item->setProperty("options",options);item->setProperty("missing",missing);
                list.add(juce::var(item));
            }
            auto* fixture=new juce::DynamicObject();
            fixture->setProperty("phrases",7);fixture->setProperty("sections",list);
            if(mailbox.createDirectory().failed() || !mailbox.getChildFile("song.data").replaceWithText(juce::JSON::toString(juce::var(fixture))))return false;
            showPage(5);
            song.selected="Low";song.picks->setProperty("Low","Low1");
            // Fake a song playing Low's picked phrase halfway through.
            auto* route=new juce::DynamicObject();
            route->setProperty("source","Song");route->setProperty("now","Low");route->setProperty("pick","Low1");route->setProperty("next","LowB");
            if(!mailbox.getChildFile("route.jsondata").replaceWithText(juce::JSON::toString(juce::var(route))))return false;
            song.update();song.selected="Low";
            meters[0]=4;meters[1583]=1;meters[1584]=2;
            if(!song.live() || !song.playing(song.section("Low")["options"][1]) || song.playing(song.section("Low")["options"][0]))return false;
            if(!song.placedHere(song.section("Low")["options"][2]) || song.spot(song.section("Low")["options"][2],song.section("Low"))!="Placed here  /  made for Mid")return false;
            if(!song.isVisible() || !songButton->lit || tree.isVisible() || song.pickIndex(song.section("Low"))!=1 || song.section("LowB")["via"]!="Low")return false;
            status.setText("Click a section to select it. Double-click to play the song from there.",juce::dontSendNotification);
            transport->setSymbol(G::play,"Play song");
            auto image=createComponentSnapshot(getLocalBounds(),true,1.f);
            juce::FileOutputStream stream(out.getChildFile("song.png"));
            if(!stream.openedOk()||!stream.setPosition(0)||stream.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(image,stream))return false;
            meters[0]=0;mailbox.getChildFile("route.jsondata").deleteFile();
            showPage(3);
            if(!songButton->lit || canonButton->isVisible())return false;
        }
        {
            // Studio paints before the player sends its first view.
            showPage(4);
            if(!studio.data.isVoid())return false;
            auto image=createComponentSnapshot(getLocalBounds(),true,1.f);
            juce::FileOutputStream stream(out.getChildFile("studio-empty.png"));
            if(!stream.openedOk()||!stream.setPosition(0)||stream.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(image,stream))return false;
            showPage(0);
        }
        for(int i=0;i<4;++i){
            canon.phrases=false;
            showPage(i);
            setBasic(true,false);
            if(studioButton->isVisible() || depthB.isVisible() || axis.isVisible() || partPicker.isVisible() ||
               variationName.isVisible() || (i==0 && (!direction.isVisible()||!howMany.isVisible())))return false;
            transport->setSymbol(G::play,i==3?Str("Play mix"):i==2?Str("Run"):"Play "+sourceTake.getText());
            status.setText("Choose Advanced for Studio and detailed controls. Press F1 for the guide.",juce::dontSendNotification);
            auto image=createComponentSnapshot(getLocalBounds(),true,1.f);
            juce::FileOutputStream stream(out.getChildFile("basic"+Str(i)+".png"));
            if(!stream.openedOk()||!stream.setPosition(0)||stream.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(image,stream))return false;
            setBasic(false,false);
            if(!studioButton->isVisible() || (i==0 && !depthB.isVisible()))return false;
        }
        for(int i=0;i<6;++i){
            auto view=root.getChildFile("layout"+Str(i)+".data");
            if(!view.existsAsFile())break;
            page=4;studioButton->lit=true;canonButton->lit=false;
            for(auto* b:keys)if(b->workspace>=0)b->setVisible(false);
            for(int j=getNumChildComponents();--j>=0;){
                auto* c=getChildComponent(j);if(c->getY()>=202 && c->getY()<638)c->setVisible(false);
            }
            for(auto* c:{&variation,&sourceTake,&roundPicker,&axis,&howMany})c->setVisible(false);
            studio.setVisible(true);studio.toFront(false);
            studio.apply(juce::JSON::parse(view));
            status.setText("Studio    /    "+guideChapter(),juce::dontSendNotification);
            transport->setSymbol(G::play,"Listen");
            auto image=createComponentSnapshot(getLocalBounds(),true,1.f);
            juce::FileOutputStream stream(out.getChildFile("studio"+Str(i)+".png"));
            if(!stream.openedOk()||!stream.setPosition(0)||stream.truncate().failed()||!juce::PNGImageFormat().writeImageToStream(image,stream))return false;
            page=3;
        }
        showPage(0);
        howMany.setSelectedId(1,juce::sendNotificationSync);
        if(depthC.isEnabled() || !direction.isVisible())return false;
        if(ids.size()){
            tree.picked=ids[0];tree.update();syncWorkspace();
            if(sourceTake.isVisible() || roundPicker.isVisible() || !tree.actions[7]->isVisible())return false;
            perform("Cancel fork");
            if(!tree.picked.isEmpty() || !sourceTake.isVisible())return false;
        }
        return true;
    }
    explicit SamuraiPanel(bool realtime=true) {
        setSize(1230,682);
        setWantsKeyboardFocus(true);
        setLookAndFeel(&hardware);
        heat.setRange(0,100,1);
        heat.setValue(25,juce::dontSendNotification);
        buildFace();
        buildLandscape();
        focus.setBounds(489,10,321,43);
        roundPicker.setBounds(196,15,147,34);
        partPicker.setBounds(350,15,138,34);
        roundPicker.onChange=[this] {
            int idx=roundPicker.getSelectedItemIndex();
            if(idx>=0 && !busy){tree.pendingOp.clear();jump(roundNames[idx],sourceTake.getSelectedItemIndex());}
        };
        partPicker.setTextWhenNothingSelected("Jump to...");
        for(int i=1;i<=4;++i)partPicker.addItem("Low  /  bar "+Str(i),i);
        partPicker.addSectionHeading("Score sections");
        auto plan=juce::JSON::parse(root.getParentDirectory().getChildFile("variations/project/Samurai_Dynamic/authoring.json"));
        if(auto* sections=plan["sections"].getArray()) for(auto& section:*sections){
            auto name=section["name"].toString();
            sectionNames.add(name);
            bool ready=root.getChildFile("score").getChildFile(name).findChildFiles(juce::File::findFiles,false,"*.wav").size()>0;
            partPicker.addItem(name+(ready?"":"  (pending)"),100+sectionNames.size());
            partPicker.setItemEnabled(100+sectionNames.size(),ready);
        }
        partPicker.onChange=[this] {
            int id=partPicker.getSelectedId();
            if(id>100)send("Section "+sectionNames[id-101]);
            else if(id>0)send("Seek "+sourceTake.getText()+" "+Str((id-1)*.25f,3));
            partPicker.setSelectedId(0,juce::dontSendNotification);
        };
        lab.setup(plan);
        lab.setBounds(22,202,912,432);
        addChildComponent(lab);
        song.setBounds(22,202,912,432);
        addChildComponent(song);
        canon.setup(plan);
        canon.setBounds(22,202,912,432);
        addChildComponent(canon);
        tree.setBounds(22,202,912,432);
        addChildComponent(tree);
        focus.setJustificationType(juce::Justification::centredRight);
        focus.setColour(juce::Label::textColourId,C(0xffc8d4e5));
        status.setBounds(26,656,445,21);
        status.setColour(juce::Label::textColourId,C(0xffa6e4c7));
        notes.setBounds(25,385,906,34);
        notes.setColour(juce::TextEditor::backgroundColourId,C(0xff10191d));
        notes.setColour(juce::TextEditor::outlineColourId,C(0xff364052));
        notes.setColour(juce::TextEditor::focusedOutlineColourId,accent(2));
        notes.setColour(juce::TextEditor::textColourId,C(0xfffaf3e5));
        notes.setIndents(10,7);
        notes.setMultiLine(true);
        notes.setTextToShowWhenEmpty("Feedback or combination request, e.g. A hook with C drums",C(0xffb4c1bf));
        heat.setRange(0,100,1);
        heat.setValue(25,juce::dontSendNotification);
        heat.setTextValueSuffix("%");
        heat.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        heat.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        heat.setDoubleClickReturnValue(true,25.);
        heat.setMouseDragSensitivity(160);
        heat.setColour(juce::Slider::trackColourId,accent(1));
        heat.setColour(juce::Slider::thumbColourId,accent(1));
        heat.setBounds(151,477,54,52);
        heat.onValueChange=[this] {if(page==1)send("Heat");};
        addAndMakeVisible(focus);
        addAndMakeVisible(status);
        addAndMakeVisible(notes);
        addAndMakeVisible(heat);
        status.setText("Starting audio engine...",juce::dontSendNotification);
        addChildComponent(lanes);
        sourceTake.addItem("A",1);
        sourceTake.setSelectedId(1,juce::dontSendNotification);
        sourceTake.setBounds(964,176,78,34);
        for(auto* depth:{&depthB,&depthC}){
            int value=depth==&depthB?20:80;
            depth->setRange(1,depth==&depthB?100:200,1);
            depth->setValue(value,juce::dontSendNotification);
            depth->setDoubleClickReturnValue(true,value);
            depth->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            depth->setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
            depth->setMouseDragSensitivity(140);
            depth->setBounds(depth==&depthB?964:1080,217,48,48);
            depth->setName(depth==&depthB?"Close variation depth":"Wild variation depth");
            addAndMakeVisible(depth);
        }
        axis.addItemList({"Auto","Hook","Groove","Tone","Mix"},1);
        axis.setSelectedId(1,juce::dontSendNotification);
        axis.setBounds(1050,176,143,34);
        variation.setBounds(964,309,229,36);
        variation.setTextWhenNothingSelected("Save or approve a take");
        for(auto* combo:{&axis,&variation,&sourceTake,&roundPicker,&partPicker}) {
            combo->setColour(juce::ComboBox::backgroundColourId,C(0xff252c39));
            combo->setColour(juce::ComboBox::textColourId,C(0xffa6e8cb));
            addAndMakeVisible(combo);
        }
        variationName.setBounds(964,354,229,34);
        variationName.setInputRestrictions(48);
        variationName.setTextToShowWhenEmpty("Optional variation name",C(0xffa1aec0));
        variationName.setColour(juce::TextEditor::backgroundColourId,C(0xff10141d));
        variationName.setColour(juce::TextEditor::textColourId,C(0xfffaf3e5));
        variationName.setIndents(8,7);
        addAndMakeVisible(variationName);
        tree.setWantsKeyboardFocus(true);
        tree.setup();
        sourceTake.onChange=[this]{
            tree.picked.clear();tree.update();
            if(page==1)showMix(sourceTake.getSelectedItemIndex());
            if(page==0 && takeCount>5)tree.follow();
            if(active()==-5)send("Stop");
            else if(active()>=1 && active()<=takeCount && active()!=sourceTake.getSelectedId())send("Select "+sourceTake.getText());
        };
        variation.onChange=[this]{tree.picked.clear();tree.update();};
        auto remembered=home.getChildFile("active-track.txt").loadFileAsString().trim();
        if(remembered.length()==32 && remembered.containsOnly("0123456789abcdef")
            && home.getChildFile("tracks").getChildFile(remembered).getChildFile("state.json").existsAsFile()){
            root=home.getChildFile("tracks").getChildFile(remembered);
            trackId=remembered;
        }
        basic=realtime && modeFile().loadFileAsString().trim()=="basic";
        setupWorkspace();selectScope(0);
        focus.setVisible(false);
        soundtrack.setBounds(718,22,209,32);
        soundtrack.setColour(juce::ComboBox::textColourId,accent(2));
        soundtrack.setName("Soundtrack");
        addAndMakeVisible(soundtrack);
        listTracks();
        soundtrack.onChange=[this]{requestTrack();};
        refreshLibrary();
        showPage(0);
        if(!realtime)return;
        mailbox.createDirectory();
        // No pipes: nothing drains them while the player runs. It logs to <mailbox>/player.log.
        if (player->start(juce::StringArray{"python",home.getChildFile("player.py").getFullPathName(),
                                           mailbox.getFullPathName(),trackId}, 0))
            startTimerHz(timerHz);
        else status.setText("Cannot start Python player",juce::dontSendNotification);
    }
    ~SamuraiPanel() override {
        stopTimer();
        joinPreviewThread();
        setLookAndFeel(nullptr);
        if (player->isRunning()) {
            send("Quit");
            // A player that is saving outlives this panel for a while, then is ended.
            ruin_child::leave(player, 250, 20000);
        }
    }
    static bool launchWorkbench() {
        auto script = juce::File(juce::SystemStats::getEnvironmentVariable(
            "SAMURAI_OST", "P:/MCPMusic/ost")).getChildFile("workbench.py");
        return script.existsAsFile() &&
               juce::Process::openDocument("pythonw.exe", script.getFullPathName().quoted());
    }
    static void show() {
        if (ruin_prompts::enabled) {
            if (!launchWorkbench())
                ruin_prompts::post("OST Maker",
                                   "Could not start the workbench. Check SAMURAI_OST and the Python installation.",
                                   "Close");
            return;
        }
        if (!juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown() && launchWorkbench())
            return;

        struct Stage final : juce::Component, private juce::ComponentListener {
            SamuraiPanel panel;
            juce::File file=panel.modeFile().getSiblingFile("widget-scale.txt");
            int percent=100;
            std::vector<juce::Component::SafePointer<juce::Component>> controls;
            ~Stage() override {
                for(auto& control:controls)if(control)control->removeComponentListener(this);
                widgetScale=1.f;
            }
            void componentMovedOrResized(juce::Component& control,bool,bool) override {
                auto centre=control.getBounds().toFloat().getCentre();
                bool dial=dynamic_cast<juce::Slider*>(&control)!=nullptr;
                float x=juce::jmin(widgetScale,dial?1.07f:1.f);
                float y=juce::jmin(widgetScale,dial?1.07f:1.06f);
                control.setTransform(juce::AffineTransform::scale(x,y,centre.x,centre.y));
            }
            void sizeControls(juce::Component& root){
                for(auto* child:root.getChildren()){
                    float factor=percent*.01f;
                    auto* combo=dynamic_cast<juce::ComboBox*>(child);
                    auto* editor=dynamic_cast<juce::TextEditor*>(child);
                    bool dial=dynamic_cast<juce::Slider*>(child)!=nullptr;
                    if(combo || editor || dial || dynamic_cast<Key*>(child)){
                        // Keep the centre of each layout slot anchored as pages change.
                        if(!watching){
                            child->addComponentListener(this);
                            controls.emplace_back(child);
                        }
                        componentMovedOrResized(*child,true,true);
                        if(combo)combo->lookAndFeelChanged();
                        if(editor)editor->applyFontToAllText(juce::Font(juce::FontOptions(14.f*juce::jmax(1.f,factor))));
                    }else if(!dynamic_cast<juce::Label*>(child))sizeControls(*child);
                }
            }
            bool watching=false;
            void applyScale(int value,bool save=true){
                float ratio=float(value)/percent;
                percent=value;
                widgetScale=value*.01f;
                panel.scaleKey->caption="UI Scale "+juce::String(value)+"%";
                sizeControls(panel);
                watching=true;
                panel.tree.scale(ratio,{456.f,199.f});
                panel.status.setFont(juce::Font(juce::FontOptions(14.f*widgetScale)));
                panel.repaint();
                if(!save)return;
                file.getParentDirectory().createDirectory();
                if(!file.replaceWithText(juce::String(value)))
                    panel.status.setText("Could not save UI scale",juce::dontSendNotification);
            }
            bool keyPressed(const juce::KeyPress& key) override {
                if(key.getModifiers().isCtrlDown() && key.getKeyCode()=='0'){applyScale(100);return true;}
                return false;
            }
            Stage(){
                addAndMakeVisible(panel);
                setSize(panel.getWidth(),panel.getHeight());
                int saved=file.loadFileAsString().getIntValue();
                applyScale(saved>=75 && saved<=135?saved:100,false);
                panel.resetScale=[this]{applyScale(100);};
                panel.chooseScale=[this]{
                    juce::PopupMenu menu;
                    menu.addSectionHeader("Widget size");
                    for(int i:{75,90,100,110,125,135})
                        menu.addItem(i,juce::String(i)+"%"+(i==100?"    F10":""),true,percent==i);
                    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(panel.scaleKey),
                        [safe=juce::Component::SafePointer<Stage>(this)](int id){
                            if(safe && id)safe->applyScale(id);
                        });
                };
            }
            void paint(juce::Graphics& g) override {ruin::fillAll(g, juce::Colour(0xff0c1016));}
            void resized() override {
                if(getWidth()<1||getHeight()<1)return;
                float scale=juce::jmin(float(getWidth())/panel.getWidth(),float(getHeight())/panel.getHeight());
                panel.setTransform(juce::AffineTransform::scale(scale).translated(
                    .5f*(getWidth()-scale*panel.getWidth()),.5f*(getHeight()-scale*panel.getHeight())));
            }
        };
        struct Window final : juce::DocumentWindow, juce::DeletedAtShutdown {
            juce::Rectangle<int> restore;
            bool maximised=false;
            void toggle(Stage& stage){
                auto& button=*stage.panel.screenKey;
                if(restore.isEmpty()){
                    auto* display=juce::Desktop::getInstance().getDisplays().getDisplayForRect(getBounds());
                    if(!display)return;
                    auto screen=display->totalArea;
                    maximised=isFullScreen();
                    if(maximised)setFullScreen(false);
                    restore=getBounds();
                    setResizable(false,false);
                    setUsingNativeTitleBar(false);
                    setTitleBarHeight(0);
                    setBounds(screen);
                }else{
                    setTitleBarHeight(26);
                    setUsingNativeTitleBar(true);
                    setResizable(true,false);
                    setBounds(restore);
                    restore={};
                    if(maximised)setFullScreen(true);
                }
                button.lit=!restore.isEmpty();
                button.caption=button.lit?"Exit  F11":"Fullscreen";
                button.repaint();
                toFront(true);
                stage.panel.grabKeyboardFocus();
            }
            Window() : DocumentWindow("Samurai OST Maker", juce::Colour(0xff191c23),
                                      juce::DocumentWindow::allButtons) {
                setUsingNativeTitleBar(true);
                setResizable(true,false);
                setResizeLimits(740,435,16384,16384);
                auto* stage=new Stage();
                stage->panel.toggleScreen=[this,stage]{toggle(*stage);};
                setContentOwned(stage,true);
                centreWithSize(getWidth(), getHeight());
                setVisible(true);
            }
            void closeButtonPressed() override { delete this; }
        };
        static juce::Component::SafePointer<Window> window;
        if (window == nullptr) window = new Window();
        window->toFront(true);
    }
};
}
