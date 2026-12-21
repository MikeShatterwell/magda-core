    // Studio views share the transport and run through the same serialized player queue.
    struct StudioCanvas final : juce::Component {
        SamuraiPanel& panel;
        juce::var data;
        juce::Time stamp;
        juce::TextEditor note;
        Str noteText[2];
        int noteSlot=0;
        int over=-1;
        explicit StudioCanvas(SamuraiPanel& owner):panel(owner){
            note.setMultiLine(true,true);
            note.setBounds(830,290,330,67);
            note.setInputRestrictions(500);
            note.setTextToShowWhenEmpty("What should change at this point?",C(0xffa0aeba));
            note.setColour(juce::TextEditor::backgroundColourId,C(0xff101824));
            note.setColour(juce::TextEditor::textColourId,accent(2));
            addChildComponent(note);
        }
        static C tone(Str s){
            if(s=="blue")return C(0xff82caff);
            if(s=="mint")return accent(2);
            if(s=="gold")return C(0xffffc27a);
            if(s=="rose")return C(0xffff9386);
            if(s=="violet")return accent(3);
            if(s=="grid")return C(0xff2b3743);
            if(s=="dim")return C(0xffadbecd);
            if(s=="well")return C(0xff0e1722);
            if(s=="bar")return C(0xff202b39);
            if(s=="button")return C(0xff334253);
            if(s=="tab")return C(0xff202b39);
            return C(0xffebf2fa);
        }
        void apply(juce::var view){
            if(!view["items"].isArray())return;
            data=view;over=-1;
            // One editor, two texts: the listening note on Compare and the direction for ACE never mix.
            int shown=int(data["page"]),slot=shown==8?1:0;
            if(slot!=noteSlot){
                noteText[noteSlot]=note.getText();
                note.setText(noteText[slot],false);
                note.setTextToShowWhenEmpty(slot?"Style, instruments and energy for ACE. Empty uses the direction shown below.":"What should change at this point?",C(0xffa0aeba));
                noteSlot=slot;
            }
            note.setVisible(shown==2 || shown==8);
            panel.direction.setVisible(panel.page==4 && int(data["page"])==0);
            if(panel.direction.isVisible())panel.direction.setBounds(965,149,226,43);
            panel.studioHeat.setVisible(panel.page==4 && (int(data["page"])==4 || int(data["page"])==2));
            repaint();
        }
        void poll(){
            auto result=panel.mailbox.getChildFile("studio.return");
            if(result.existsAsFile()){
                auto selection=juce::JSON::parse(result);
                result.deleteFile();
                auto token=selection["base"].toString();
                auto id=token.upToFirstOccurrenceOf(":",false,false);
                auto index=panel.labels.indexOf(token.getLastCharacters(1));
                if(panel.roundNames.contains(id) && index>=0){
                    panel.tree.refs.clear();
                    if(auto* refs=selection["refs"].getArray())
                        for(auto& ref:*refs)if(ref.toString()!=token)panel.tree.refs.add(ref.toString());
                    panel.tree.picked.clear();
                    panel.showPage(0);
                    if(id!=panel.round)panel.jump(id,index);
                    else {panel.sourceTake.setSelectedId(index+1,juce::dontSendNotification);panel.tree.follow();}
                }
            }
            if(panel.page!=4)return;
            auto f=panel.mailbox.getChildFile("studio.data");
            if(!f.existsAsFile()||f.getLastModificationTime()==stamp)return;
            auto view=juce::JSON::parse(f);
            if(view.isObject()){stamp=f.getLastModificationTime();apply(view);}
        }
        static juce::Rectangle<int> rect(const juce::var& v){return {int(v["x"]),int(v["y"]),int(v["w"]),int(v["h"])};}
        int hit(juce::Point<int> pt)const{
            auto& items=data["items"];
            for(int i=items.size();--i>=0;){
                auto& v=items[i];
                if(rect(v).contains(pt)&&(v["cmd"].toString().isNotEmpty()||v["menu"].size()))return i;
            }
            return -1;
        }
        void mouseMove(const juce::MouseEvent& e)override{
            over=hit(e.getPosition());setMouseCursor(over<0?juce::MouseCursor::NormalCursor:juce::MouseCursor::PointingHandCursor);repaint();
        }
        void mouseExit(const juce::MouseEvent&)override{over=-1;repaint();}
        void mouseUp(const juce::MouseEvent& e)override{
            int i=hit(e.getPosition());
            if(i<0 || panel.busy || i!=hit(e.getMouseDownPosition()))return;
            auto v=data["items"][i];
            if(v["menu"].size()){
                juce::PopupMenu menu;
                juce::StringArray cmds;
                for(auto& pair:*v["menu"].getArray()){
                    if(pair.size()<2)continue;
                    cmds.add(pair[1].toString());
                    menu.addItem(cmds.size(),pair[0].toString());
                }
                auto safe=juce::Component::SafePointer<StudioCanvas>(this);
                menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(rect(v))).withMinimumWidth(rect(v).getWidth()),[safe,cmds](int selected){
                    if(safe && selected>0 && safe->isVisible())safe->panel.send("Studio "+cmds[selected-1]);
                });
            }else panel.send("Studio "+v["cmd"].toString());
        }
        void paint(juce::Graphics& g)override{
            well(g,0,0,1186,432);
            auto& items=data["items"];
            if(!items.size())text(g,"Opening Studio...",24,27,400,40,20,accent(2),true);
            for(int i=0;i<items.size();++i){
                auto& v=items[i];
                auto r=rect(v);
                auto b=r.toFloat();
                auto kind=v["kind"].toString(),key=v["color"].toString();
                auto col=tone(key);
                bool control=kind=="button"||kind=="menu";
                if(kind=="wave"){
                    auto& values=v["values"];
                    if(values.size()){
                        float step=b.getWidth()/values.size();
                        for(int j=0;j<values.size();++j){
                            float h=juce::jmax(1.f,float(values[j])*b.getHeight()*.45f);
                            g.setColour(col.withAlpha(.86f));g.fillRect(b.getX()+step*j,b.getCentreY()-h,step*.77f,h*2);
                        }
                        if(panel.active()==-16 && panel.meters[3]>0){
                            g.setColour(C(0xffffffff));g.drawVerticalLine(r.getX()+int(r.getWidth()*panel.meters[2]/panel.meters[3]),b.getY(),b.getBottom());
                        }
                    }
                    continue;
                }
                if(control||kind=="box"){
                    bool sw=bool(v["switch"]);
                    if(sw)col=key=="rose"?C(0xff603947):key=="blue"?C(0xff234e70):C(0xff26384a);
                    if(control && i==over)col=col.brighter(.21f);
                    g.setColour(col);::magda::ruin::fillRoundedRectangle(g, b,juce::jmin(5.f,b.getWidth()*.2f,b.getHeight()*.2f));
                    if(!control)continue;
                    if(sw){
                        float scale=b.getWidth()<90?.68f:1.f;
                        switchGlyph(g,b.getX()+4,b.getCentreY()-6.5f*scale,bool(v["checked"]),key=="rose"?accent(1):accent(2),scale);
                        r.removeFromLeft(int(24*scale)+5);
                    }else if(key!="tab" && !v["operation"].toString().startsWith("Page ") && !v["operation"].toString().startsWith("Cell ")){
                        g.setColour(C(0x44ffffff));g.drawHorizontalLine(int(b.getY()+1),b.getX()+4,b.getRight()-4);
                        if(int(data["page"])==1 && b.getWidth()>35){
                            g.setColour(impactInk(v["scope"].toString()));::magda::ruin::fillRoundedRectangle(g, b.getX()+1,b.getY()+3,3.f,b.getHeight()-6,1.f);
                        }
                    }
                    bool plain=sw||key=="button"||key=="tab";
                    col=plain?C(0xffe3edf4):C(0xff0d1a27);
                    if(kind=="menu"){
                        float x=b.getRight()-15,y=b.getCentreY();
                        juce::Path arrow;arrow.addTriangle(x-4,y-2,x+4,y-2,x,y+3);
                        g.setColour(col);g.fillPath(arrow);r.removeFromRight(19);
                    }
                    r.reduce(3,0);
                }
                auto label=v["label"].toString();
                auto size=float(int(v["size"]));
                g.setColour(col);
                g.setFont(juce::Font(juce::FontOptions(size,(control||kind=="title")?juce::Font::bold:juce::Font::plain)));
                ::magda::ruin::drawFittedText(g, label,r,control?juce::Justification::centred:juce::Justification::centredLeft,1,.76f);
            }
            if(over<0 || panel.busy || int(data["page"])!=1)return;
            auto cmd=items[over]["operation"].toString();
            if(cmd!="Insert" && cmd!="Remove" && !cmd.startsWith("Move "))return;
            for(int i=0;i<items.size();++i){
                auto& cell=items[i];
                if(!cell["operation"].toString().startsWith("Cell ") || cell["color"].toString()!="mint")continue;
                auto bounds=rect(cell);
                int from=cell["operation"].toString().fromFirstOccurrenceOf(" ",false,false).getIntValue();
                int count=0;
                for(int k=0;k<items.size();++k)if(items[k]["label"].toString().startsWith("Go to"))count=items[k]["menu"].size();
                bool remove=cmd=="Remove",copy=cmd=="Insert";
                int step=remove?0:cmd=="Move -1"?-1:1;
                if((copy && count>=54) || (remove && count<=1) || (!copy && (from+step<0 || from+step>=count)))return;
                auto tint=tone(remove?"rose":"mint");
                auto dst=bounds.translated(step*65,0);
                if(dst.getX()<0 || dst.getRight()>800)dst=bounds;
                g.setColour(tint.withAlpha(.18f));g.fillRect(dst.getX(),dst.getY(),62,136);
                g.setColour(tint);g.drawRoundedRectangle(dst.toFloat().withHeight(136),5,2);
                if(remove)g.drawLine(float(dst.getX()),float(dst.getY()+44),float(dst.getRight()),float(dst.getY()),3);
                else {
                    g.setColour(tone("well"));::magda::ruin::fillRoundedRectangle(g, dst.toFloat().reduced(2),4);
                    text(g,(copy?Str("+ "):Str())+cell["label"].toString(),dst.getX()+2,dst.getY(),58,44,14,tint,true,juce::Justification::centred);
                }
                auto msg=(copy?Str("Repeat  "):remove?Str("Remove  "):Str("Move  "))+cell["label"].toString()+
                    (remove?Str("  /  cell "):Str("  /  to cell "))+Str(from+step+1);
                g.setColour(tone("well"));::magda::ruin::fillRoundedRectangle(g, 13,338,780,42,5);
                text(g,"PREVIEW     "+msg,24,338,750,42,16,tint,true);
                return;
            }
        }
    };
    juce::Slider studioHeat;
    StudioCanvas studio{*this};
    Key* studioButton=nullptr;

