    // A view of the current transport, with the next musical boundary kept separate
    // from the instantaneous fader. All routing and file I/O stay in the player.
    Key* labButton=nullptr;
    struct HeatLab : juce::Component {
        SamuraiPanel& panel;
        juce::ComboBox source;
        juce::Slider fader;
        juce::OwnedArray<Key> buttons;
        Key *decay=nullptr,*song=nullptr,*slow=nullptr,*start=nullptr;
        juce::var info,sections;
        Str selected="Intro";
        C mint{0xff7de4cb},gold{0xffffc168},white{0xfff3f5ef},grey{0xffafbec4};
        explicit HeatLab(SamuraiPanel& p):panel(p){}
        void setup(juce::var plan){
            sections=plan["sections"];
            source.addItemList({"Sketch A","Sketch B","Sketch C","Primary","Weighted","Score stems"},1);
            source.setSelectedId(1,juce::dontSendNotification);
            source.onChange=[this]{
                if(panel.active()==-4)panel.send("Stop");
                update();panel.syncWorkspace();
            };
            source.setBounds(13,10,147,32);
            addAndMakeVisible(source);
            fader.setRange(0,100,1);
            fader.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
            fader.getValueObject().referTo(panel.heat.getValueObject());
            fader.setColour(juce::Slider::thumbColourId,gold);
            fader.setColour(juce::Slider::trackColourId,gold);
            fader.setBounds(109,267,477,29);
            fader.onValueChange=[this]{if(isVisible()){panel.heat.setValue(fader.getValue(),juce::dontSendNotification);panel.send("Heat");}};
            addAndMakeVisible(fader);
            auto make=[this](Str op,Str label,G glyph,int x,int y,int w){
                auto* b=buttons.add(new Key(op,label,glyph));
                b->setBounds(x,y,w,32);
                b->onClick=[this,op]{
                    if(op=="Run"){
                        auto id=source.getSelectedId();
                        Str mode=id<=maxTakes?Str::charToString('A'+id-1):id==103?Str("Score"):source.getText();
                        panel.send("Rehearse "+mode+" "+selected);
                    }else panel.send(op);
                };
                addAndMakeVisible(b);
                return b;
            };
            start=make("Run","Run Intro",G::play,168,10,155);
            start->tint=mint;start->lit=true;
            song=make("Song 1/2","Song 1",G::loop,334,10,105);
            make("Explore","Explore",G::search,447,10,105);
            make("Combat","Combat",G::meter,559,10,107);
            make("Outro","Outro",G::next,673,10,99);
            slow=make("Slow motion","Slow FX",G::clock,780,10,119);
            decay=make("Decay","Hold",G::clock,598,266,144);
            make("Pulse","+15% heat",G::plus,751,266,148);
        }
        bool ready(int index)const{
            if(index<0 || index>=sections.size())return false;
            int mode=source.getSelectedId();
            if(mode<=maxTakes)return true;
            if(mode==103)return panel.partPicker.isItemEnabled(101+index);
            auto h=fader.getValue();
            return panel.sectionAssigned(sections[index]["name"].toString(),h<30?0:h<65?1:2);
        }
        void update(){
            info=juce::JSON::parse(panel.mailbox.getChildFile("route.jsondata"));
            bool live=panel.active()==-4;
            bool falls=bool(info["decay"]);
            decay->caption="Heat decay";
            decay->lit=live && falls;
            song->lit=panel.meters[5]>0;
            song->caption=panel.meters[5]>0?"Song 2":"Song 1";
            slow->lit=panel.meters[4]>0;
            bool available=ready(panel.sectionNames.indexOf(selected));
            start->setEnabled(available);start->setAlpha(available?1.f:.48f);
            start->caption=available?(live?Str("Restart "):Str("Run "))+selected:Str("No audio here");
            repaint();
        }
        void mouseDown(const juce::MouseEvent& e) override {
            if(e.y<327 || e.y>=395 || e.x<12 || e.x>=894)return;
            int i=(e.y-327)/34*14+(e.x-12)/63;
            if(i>=sections.size())return;
            if(!ready(i)){
                panel.status.setText("No source for "+sections[i]["name"].toString()+" at this heat. Choose a sketch or assign audio in Canon.",juce::dontSendNotification);
                return;
            }
            selected=sections[i]["name"].toString();
            update();
            if(panel.active()==-4)panel.send("Queue "+selected);
            repaint();
        }
        void paint(juce::Graphics& g)override{
            well(g,0,0,912,432);
            auto now=info["now"].toString(),next=info["next"].toString();
            bool live=panel.active()==-4 && now.isNotEmpty(),two=panel.meters[5]>0;
            int h=live?int(info["heat"]):int(panel.heat.getValue());
            int idx=live?int(info["level"]):h<30?0:h<65?1:2;
            Str level=idx==0?"Low":idx==1?"Mid":"High";
            auto sourceName=info["source"].toString();
            if(sourceName.length()==1)sourceName="Sketch "+sourceName;
            text(g,"Heat map",15,5,162,37,21,white,true);
            text(g,"Low    0-29%",333,6,164,34,15,C(0xff78bde8),true);
            text(g,"Mid    30-64%",510,6,164,34,15,gold,true);
            text(g,"High    65-100%",700,6,195,34,15,accent(1),true);
            g.setColour(C(0xff33404c));g.drawHorizontalLine(42,15,892);
            text(g,"REQUESTED",15,48,120,18,12,grey,true);
            text(g,level+"   "+Str(h)+"%",15,64,145,27,21,gold,true);
            text(g,"PLAYING     "+sourceName,173,48,306,18,12,grey,true);
            text(g,live?now+"    /    bar "+info["bar"].toString()+" of "+info["bars"].toString():"Ready to rehearse",173,64,311,26,18,mint,true);
            bool missing=info["error"].toString().isNotEmpty();
            text(g,missing?Str("MISSING AUDIO   /   STOPS AT EXIT"):live?"NEXT    /    "+info["why"].toString():Str("NEXT"),493,48,402,18,12,missing?accent(1):grey,true);
            text(g,live?next+"    /    after bar "+info["at"].toString():"Choose a start section below",493,64,405,26,18,missing?accent(1):white,true);
            C colors[]={C(0xff64b4ed),gold,C(0xffff906c)};
            int cuts[]={0,30,65,100};
            text(g,"LAYER",15,94,99,20,12,grey,true);
            text(g,"GAIN      CURRENT SOURCE",602,94,292,20,12,grey,true);
            for(int j=0;j<3;++j){
                Str name=(two?Str("Alt"):Str())+Str(j==0?"Low":j==1?"Mid":"High");
                const auto& spec=sections[panel.sectionNames.indexOf(name)];
                int x=121+cuts[j]*46/10,end=121+cuts[j+1]*46/10;
                text(g,name+"   "+Str(cuts[j])+"%",x+3,93,end-x-4,20,13,colors[j],true);
                for(int i=0;i<8;++i){
                    auto role=panel.canon.roles[i];
                    auto id=juce::Identifier(role);
                    auto gate=spec["layers"][id].toString();
                    int y=117+i*18;
                    if(!j){
                        text(g,role,15,y-3,102,17,13,white,true);
                        Str tag=info["tags"][id].toString();
                        if(!tag.isEmpty()){
                            float gain=juce::jlimit(0.f,1.f,float(info["levels"][id])*.01f);
                            g.setColour(C(0xff2d3947));::magda::ruin::fillRoundedRectangle(g, 601.f,y+12.f,48,2,1);
                            g.setColour(mint);::magda::ruin::fillRoundedRectangle(g, 601.f,y+12.f,gain*48.f,2,1);
                            g.setColour(mint.withAlpha(.09f*gain));::magda::ruin::fillRoundedRectangle(g, 652.f,y-3.f,238,16,3);
                        }
                        text(g,tag.isEmpty()?Str("-"):info["levels"][id].toString()+"%",602,y-3,49,17,13,mint,true);
                        text(g,tag.isEmpty()?Str("Inactive"):tag,658,y-3,237,17,13,tag.isEmpty()?grey:white);
                    }
                    g.setColour(C(0xff202d33));g.fillRect(x,y,end-x-3,11);
                    if(gate.isEmpty())continue;
                    int lo=gate.getIntValue(),hi=gate.fromFirstOccurrenceOf("-",false,false).getIntValue();
                    for(int u=x;u<end-3;++u){
                        float v=(u-121)/4.6f;
                        float gain=gate.startsWith("param")?(panel.meters[4]>0?1.f:.12f):hi<=lo?1.f:juce::jlimit(0.f,1.f,(v-lo)/(hi-lo));
                        g.setColour(colors[j].withAlpha(gain*(idx==j?.97f:.56f)));
                        g.drawVerticalLine(u,float(y),float(y+11));
                    }
                }
            }
            g.setColour(white);g.fillRect(120+int(h*4.6),114,2,145);
            text(g,"HEAT   "+Str(h)+"%",15,267,102,29,14,gold,true);
            text(g,"SECTION   /   "+Str(live?"Click to queue on the next bar":"Choose a start, then press Run"),14,300,542,24,13,white,true);
            text(g,"NOW",710,300,55,24,12,mint,true);
            text(g,"NEXT",775,300,53,24,12,gold,true);
            text(g,"START",837,300,61,24,12,accent(3),true);
            for(int i=0;i<sections.size();++i){
                Str n=sections[i]["name"].toString();
                int x=12+63*(i%14),y=327+34*(i/14);
                C ink=n==now?mint:n==next?gold:n==selected?accent(3):grey;
                if(!ready(i) && n!=now)ink=ink.withAlpha(.42f);
                g.setColour(ink.withAlpha(n==now?.36f:.12f));::magda::ruin::fillRoundedRectangle(g, float(x),float(y),60,29,3);
                if(n==now||n==next||n==selected){g.setColour(ink);g.drawRoundedRectangle(x+.5f,y+.5f,59,28,3,1);}
                if(live && n==now && panel.meters[1584]>0){
                    g.setColour(mint.withAlpha(.9f));
                    ::magda::ruin::fillRoundedRectangle(g, float(x+3),float(y+25),54*juce::jlimit(0.f,1.f,panel.meters[1583]/panel.meters[1584]),2,1);
                }
                text(g,n,x,y,60,29,12,ink,true,juce::Justification::centred);
            }
            bool sketch=live?sourceName.startsWith("Sketch"):source.getSelectedId()<=maxTakes;
            text(g,missing?info["error"].toString():!start->isEnabled()?Str("Dim sections have no audio at this heat. Pick a lit section, select a sketch or assign phrases in Canon."):sketch?Str("Sketch simulation   /   Heat chart shows template gates. Build, drop and rest use the selected loop."):Str("Template gates above   /   Weighted draws once per layer on section entry. Missing sections stop playback."),15,396,884,29,14,missing?accent(1):grey);
        }
    } lab{*this};

