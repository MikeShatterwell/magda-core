    // The whole template as one playable song: which sections have phrases, how many, and what is missing.
    // The player owns the phrase lists (song.data) and the playback; this view only picks and requests.
    Key* songButton=nullptr;
    struct SongMap : juce::Component {
        SamuraiPanel& panel;
        juce::var data,info;
        Str selected;
        juce::DynamicObject::Ptr picks=new juce::DynamicObject();
        C mint{0xff7de4cb},gold{0xffffc168},white{0xfff3f5ef},grey{0xffafbec4},red{0xffff887e};
        // Section cards stack one sheet per phrase; the strip below lists the selected section's phrases.
        static constexpr int cardTop=150,cardW=116,cardH=40,rowStep=50,chipY=368,chipH=58,chipW=146,shown=5;
        int first=0;
        explicit SongMap(SamuraiPanel& p):panel(p){}
        juce::var section(Str name)const{
            if(auto* list=data["sections"].getArray())for(auto& s:*list)if(s["name"].toString()==name)return s;
            return {};
        }
        const Tree::Block* block(Str name)const{
            for(auto& b:panel.tree.blocks)if(b.name==name)return &b;
            return nullptr;
        }
        bool live()const{return panel.active()==-4 && info["source"].toString()=="Song";}
        int pickIndex(const juce::var& s)const{
            auto want=picks->getProperty(juce::Identifier(s["name"].toString())).toString();
            for(int i=0;i<s["options"].size();++i)if(s["options"][i]["id"].toString()==want)return i;
            return 0;
        }
        Str pickName(const juce::var& s)const{
            if(!s["options"].size())return {};
            auto o=s["options"][pickIndex(s)];
            return o["round"].toString()+o["letter"].toString()+"  "+o["name"].toString().upToFirstOccurrenceOf("  /",false,false);
        }
        void update(){
            data=juce::JSON::parse(panel.mailbox.getChildFile("song.data"));
            info=juce::JSON::parse(panel.mailbox.getChildFile("route.jsondata"));
            if(selected.isEmpty() || !section(selected).isObject())
                if(auto* list=data["sections"].getArray())for(auto& s:*list)if(s["options"].size()){selected=s["name"].toString();break;}
            repaint();
        }
        juce::var picked()const{return juce::var(picks.get());}
        void cycle(Str name,int step){
            auto s=section(name);
            int n=s["options"].size();
            if(n<2){panel.status.setText(n?name+" has one phrase. Approve another take for this section to compare.":name+" has nothing to play yet.",juce::dontSendNotification);return;}
            if(name!=selected)first=0;
            selected=name;
            pick(name,(pickIndex(s)+step+n)%n);
        }
        void play(Str name){
            if(!section(name)["options"].size()){panel.status.setText(name+" has nothing to play yet.",juce::dontSendNotification);return;}
            if(name!=selected)first=0;
            selected=name;
            if(live())panel.send("Queue "+name);
            else panel.send("Run song "+name);
            repaint();
        }
        int cardAt(juce::Point<int> p)const{
            if(p.y<cardTop || p.x<12)return -1;
            int col=(p.x-12)/128,row=(p.y-cardTop)/rowStep;
            if(col>6 || (p.x-12)%128>=cardW || (p.y-cardTop)%rowStep>=cardH)return -1;
            return row*7+col;
        }
        static C roleColour(Str r){
            if(r=="Bed")return C(0xffb59cff);
            if(r=="Drums")return C(0xffffc168);
            if(r=="Bass")return C(0xff82caff);
            if(r=="Synth")return C(0xff7de4cb);
            if(r=="Band")return C(0xffff9386);
            if(r=="Lead")return C(0xffffa04d);
            if(r=="Vox")return C(0xffff8fd0);
            return C(0xffafbec4);
        }
        static void triangle(juce::Graphics& g,float x,float y,C ink){
            juce::Path p;p.addTriangle(x,y,x,y+9,x+7.5f,y+4.5f);
            g.setColour(ink);g.fillPath(p);
        }
        bool playing(const juce::var& o)const{return live() && info["now"].toString()==selected && info["pick"].toString()==o["id"].toString();}
        float progress()const{return panel.meters[1584]>0?juce::jlimit(0.f,1.f,panel.meters[1583]/panel.meters[1584]):0.f;}
        bool placedHere(const juce::var& o)const{
            if(auto* list=o["placed"].getArray())for(auto& v:*list)if(v.toString()==selected)return true;
            return false;
        }
        Str spot(const juce::var& o,const juce::var& s)const{
            Str made=o["made"].toString(),via=s["via"].toString();
            if(via!=selected)return "Borrowed from "+via;
            if(made==selected)return "Made here";
            return "Placed here  /  made for "+(made.isEmpty()?Str("Compose"):made);
        }
        juce::Rectangle<int> chip(int k)const{return {14+k*152,chipY,chipW,chipH};}
        juce::Rectangle<int> placeChip()const{return {782,chipY,118,chipH};}
        void pick(Str name,int i){
            auto s=section(name);
            if(i<0 || i>=s["options"].size())return;
            picks->setProperty(juce::Identifier(name),s["options"][i]["id"]);
            if(name==selected)first=juce::jlimit(juce::jmax(0,i-shown+1),i,first);
            panel.send("Pick");
            panel.status.setText(name+"   /   phrase "+Str(i+1)+" of "+Str(s["options"].size())+"   /   "+pickName(s)+(live() && info["now"].toString()==name?"   /   swaps on the next bar":""),juce::dontSendNotification);
            repaint();panel.repaint();
        }
        void placeMenu(){
            juce::PopupMenu menu;
            juce::StringArray ids;
            auto here=section(selected);
            juce::StringArray already;
            if(here["via"].toString()==selected)for(int i=0;i<here["options"].size();++i)already.add(here["options"][i]["id"].toString());
            menu.addSectionHeader("Place an approved phrase in "+selected);
            if(auto* list=data["sections"].getArray())for(auto& s:*list){
                if(s["via"].toString()!=s["name"].toString())continue;
                juce::PopupMenu sub;
                for(int i=0;i<s["options"].size();++i){
                    auto o=s["options"][i];
                    auto id=o["id"].toString();
                    if(ids.contains(id) || o["made"].toString()!=s["name"].toString())continue;
                    ids.add(id);
                    sub.addItem(ids.size(),o["round"].toString()+o["letter"].toString()+"   "+o["name"].toString(),!already.contains(id));
                }
                if(sub.getNumItems())menu.addSubMenu("Made for "+s["name"].toString(),sub);
            }
            if(ids.isEmpty())menu.addItem(-1,"No approved phrases yet",false);
            auto safe=juce::Component::SafePointer<SongMap>(this);
            auto target=selected;
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(placeChip())),[safe,ids,target](int r){
                if(safe && r>0)safe->panel.send("Canon Place "+target+" 0 All",ids[r-1]);
            });
        }
        void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& w)override{
            if(e.y<chipY-20)return;
            int n=section(selected)["options"].size();
            first=juce::jlimit(0,juce::jmax(0,n-shown),first+(w.deltaY<0?1:-1));
            repaint();
        }
        void mouseDown(const juce::MouseEvent& e)override{
            auto* list=data["sections"].getArray();
            if(!list)return;
            auto p=e.getPosition();
            if(p.y>=46 && p.y<112){
                for(auto& b:panel.tree.blocks){
                    float x=timelineX(b.x),w=b.w*timelineScale();
                    if(p.x>=x && p.x<x+w){select(b.name);if(e.getNumberOfClicks()>1)play(b.name);return;}
                }
                return;
            }
            if(p.y>=chipY){
                if(placeChip().contains(p)){placeMenu();return;}
                auto s=section(selected);
                for(int k=0;k<shown;++k){
                    int i=first+k;
                    if(i>=s["options"].size() || !chip(k).contains(p))continue;
                    auto o=s["options"][i];
                    auto r=chip(k);
                    if(placedHere(o) && p.x>=r.getRight()-22 && p.y<r.getY()+20){panel.send("Canon Unplace "+selected+" 0 All",o["id"].toString());return;}
                    pick(selected,i);
                    if(e.getNumberOfClicks()>1)play(selected);
                    return;
                }
                return;
            }
            int i=cardAt(p);
            if(i<0 || i>=list->size())return;
            Str name=(*list)[i]["name"].toString();
            int local=(p.x-12)%128;
            if(p.y>=cardTop+(i/7)*rowStep+20 && (*list)[i]["options"].size()>1 && (local<22 || local>=cardW-22)){cycle(name,local<22?-1:1);return;}
            select(name);
            if(e.getNumberOfClicks()>1)play(name);
        }
        void select(Str name){
            if(name!=selected)first=0;
            selected=name;
            panel.syncWorkspace();panel.repaint();repaint();
        }
        // The timeline reuses the Compose minimap's layout, stretched to this wider strip.
        float timelineScale()const{return 886.f/888.f;}
        float timelineX(float x)const{return 13+(x-12)*timelineScale();}
        void paint(juce::Graphics& g)override{
            well(g,0,0,912,432);
            auto* list=data["sections"].getArray();
            int total=list?list->size():0,own=0,borrowed=0;
            if(list)for(auto& s:*list){
                int n=s["options"].size();
                if(n && s["via"].toString()==s["name"].toString())++own;
                else if(n)++borrowed;
            }
            text(g,"Song",15,5,80,37,21,white,true);
            text(g,Str(int(data["phrases"]))+" approved phrases   /   "+Str(own)+" of "+Str(total)+" sections have their own   /   "+Str(borrowed)+" borrow   /   "+Str(total-own-borrowed)+" missing",
                 92,6,620,34,14,grey,true);
            auto legend=[&](int x,C ink,Str s,bool dashed){
                if(dashed){g.setColour(ink.withAlpha(.5f));g.drawRoundedRectangle(x+.5f,17.5f,13,11,2,1);}
                else{g.setColour(ink);::magda::ruin::fillRoundedRectangle(g, float(x),17,14,12,2);}
                text(g,s,x+19,10,70,26,12,grey,true);
            };
            legend(684,mint,"OWN",false);legend(742,gold,"BORROWED",true);legend(836,red,"NONE",true);
            g.setColour(C(0xff33404c));g.drawHorizontalLine(42,15,897);
            auto now=live()?info["now"].toString():Str(),next=live()?info["next"].toString():Str();
            // Timeline: one block per section, to scale.
            for(int i=0;i<int(panel.tree.blocks.size());++i){
                auto& b=panel.tree.blocks[i];
                float x=timelineX(b.x),w=b.w*timelineScale();
                auto s=section(b.name);
                int n=s["options"].size();
                bool mine=n && s["via"].toString()==b.name;
                auto ink=Tree::blockColour(b);
                if(i==0 || panel.tree.blocks[i-1].family!=b.family || panel.tree.blocks[i-1].alt!=b.alt){
                    float end=x+w;
                    for(int j=i+1;j<int(panel.tree.blocks.size()) && panel.tree.blocks[j].family==b.family && panel.tree.blocks[j].alt==b.alt;++j)
                        end=timelineX(panel.tree.blocks[j].x)+panel.tree.blocks[j].w*timelineScale();
                    if(end-x>=20)text(g,b.family.toUpperCase(),int(x)-9,47,int(end-x)+18,13,10,b.alt?C(0xff8fa0b6):grey,true,juce::Justification::centred);
                }
                if(b.alt && (i==0 || !panel.tree.blocks[i-1].alt)){g.setColour(C(0xff5d6c80));g.fillRect(x-1.5f,48.f,1.f,60.f);}
                juce::Rectangle<float> r{x,60,w,36};
                if(mine){g.setColour(ink.withAlpha(b.name==now?1.f:.78f));::magda::ruin::fillRoundedRectangle(g, r,3);}
                else{
                    g.setColour((n?ink:red).withAlpha(n?.16f:.07f));::magda::ruin::fillRoundedRectangle(g, r,3);
                    juce::Path frame,dashes;frame.addRoundedRectangle(r.reduced(.5f),3);
                    const float dash[]={3.f,3.f};
                    juce::PathStrokeType(1.f).createDashedStroke(dashes,frame,dash,2);
                    g.setColour((n?ink:red).withAlpha(n?.6f:.42f));g.fillPath(dashes);
                }
                if(b.name==now){g.setColour(white);g.fillRect(x+w*progress()-1,56.f,2.f,44.f);}
                if(b.name==next){g.setColour(gold);g.drawRoundedRectangle(r.expanded(1.5f),4,1.4f);}
                if(b.name==selected){g.setColour(white);::magda::ruin::fillRoundedRectangle(g, x+2,99.f,w-4,2.f,1);}
                if(w>=12)text(g,n?Str(n):Str("-"),int(x),60,int(w),36,12,mine?C(0xff101822):n?ink:red.withAlpha(.7f),true,juce::Justification::centred);
                int k=pickIndex(s);
                for(int d=0;d<juce::jmin(n,int(w/5));++d){
                    float cx=x+w*.5f+(d-(juce::jmin(n,int(w/5))-1)*.5f)*5;
                    g.setColour(d==k?white:grey.withAlpha(.45f));g.fillEllipse(cx-1.5f,104,3,3);
                }
            }
            text(g,"SECTIONS   /   One sheet per phrase    /    Click to select    /    Double-click to play from there    /    Arrows cycle",14,114,800,24,13,white,true);
            if(list)for(int i=0;i<list->size();++i){
                auto s=(*list)[i];
                Str name=s["name"].toString(),via=s["via"].toString();
                int n=s["options"].size(),x=12+128*(i%7),y=cardTop+rowStep*(i/7);
                bool mine=n && via==name,on=name==now;
                auto* b=block(name);
                auto ink=b?Tree::blockColour(*b):grey;
                auto tone=on?mint:mine?ink:n?gold:red;
                // Sheets behind the card: one per extra phrase, up to three.
                for(int k=juce::jmin(mine?n-1:0,3);k>0;--k){
                    g.setColour(C(0xff222d3b));::magda::ruin::fillRoundedRectangle(g, float(x+3*k),float(y-3*k),float(cardW),float(cardH),5);
                    g.setColour(ink.withAlpha(.62f-.12f*k));g.drawRoundedRectangle(x+3*k+.5f,y-3*k+.5f,cardW-1.f,cardH-1.f,5,1);
                }
                g.setColour(C(name==selected?0xff26323f:0xff151d28));::magda::ruin::fillRoundedRectangle(g, float(x),float(y),cardW,cardH,5);
                g.setColour(tone.withAlpha(name==selected||on?.95f:.38f));g.drawRoundedRectangle(x+.5f,y+.5f,cardW-1,cardH-1,5,on?2.f:1.f);
                g.setColour(ink);::magda::ruin::fillRoundedRectangle(g, x+6.f,y+7.f,3,13,1);
                text(g,name,x+13,y+1,70,22,14,white,true);
                Str badge=!n?Str("none"):!mine?Str("borrows"):"x"+Str(n);
                text(g,badge,x+70,y+1,cardW-76,22,11,n?(mine?mint:gold):red,true,juce::Justification::centredRight);
                if(n){
                    bool arrows=n>1 && mine;
                    Str line=!mine?via:pickName(s);
                    int left=x+(arrows?20:8)+(on?10:0);
                    if(on)triangle(g,float(left-9),float(y+26),mint);
                    text(g,line,left,y+20,cardW-(arrows?40:14)-(on?10:0),19,11,on?mint:white.withAlpha(.8f),on,juce::Justification::centred);
                    if(arrows){
                        text(g,"<",x+3,y+20,18,19,14,mint,true,juce::Justification::centred);
                        text(g,">",x+cardW-21,y+20,18,19,14,mint,true,juce::Justification::centred);
                    }
                }else text(g,"Nothing yet",x+8,y+20,cardW-14,19,11,red.withAlpha(.8f),false,juce::Justification::centred);
                if(on){g.setColour(mint);::magda::ruin::fillRoundedRectangle(g, x+4.f,y+cardH-4.f,(cardW-8)*progress(),2.5f,1);}
            }
            // Phrase strip for the selected section.
            auto s=section(selected);
            g.setColour(C(0xff33404c));g.drawHorizontalLine(342,15,897);
            juce::StringArray gaps;
            if(auto* m=s["missing"].getArray())for(auto& v:*m)gaps.add(v.toString());
            Str via=s["via"].toString();
            int n=s["options"].size();
            text(g,"PHRASES FOR "+selected.toUpperCase(),14,344,220,24,13,white,true);
            Str note=live()&&info["error"].toString().isNotEmpty()?info["error"].toString():
                     !n?Str("Develop into it from Compose, start a root here, or place a phrase."):
                     via!=selected?"None of its own. Plays "+via+"'s phrases.":
                     gaps.isEmpty()?Str("Every layer covered."):"No phrase covers:  "+gaps.joinIntoString(", ");
            text(g,note+(n>shown?"   /   scroll for "+Str(n-shown)+" more":Str()),236,344,664,24,12,live()&&info["error"].toString().isNotEmpty()?red:grey,false,juce::Justification::centredRight);
            int k0=pickIndex(s);
            for(int k=0;k<shown && first+k<n;++k){
                int i=first+k;
                auto o=s["options"][i];
                auto r=chip(k).toFloat();
                bool on=playing(o),chosen=i==k0;
                g.setColour(C(on?0xff1d3a36:chosen?0xff26323f:0xff151d28));::magda::ruin::fillRoundedRectangle(g, r,6);
                g.setColour((on?mint:chosen?white:grey).withAlpha(on||chosen?.9f:.3f));g.drawRoundedRectangle(r.reduced(.5f),6,on?2.f:1.f);
                int x=int(r.getX()),y=int(r.getY());
                int lx=x+8;
                if(on){triangle(g,float(x+8),float(y+7),mint);lx+=11;}
                text(g,"R"+o["round"].toString()+" "+o["letter"].toString(),lx,y+2,60,20,13,on?mint:white,true);
                text(g,o["name"].toString().upToFirstOccurrenceOf("  /",false,false),lx+56,y+2,x+chipW-(placedHere(o)?22:6)-(lx+56),20,11,grey,false);
                if(placedHere(o))text(g,"x",x+chipW-20,y+2,16,18,13,red,true,juce::Justification::centred);
                int dx=x+7;
                if(auto* roles=o["roles"].getArray())for(auto& role:*roles){
                    auto ink=roleColour(role.toString());
                    auto word=role.toString();
                    int w=juce::jmax(20,int(juce::GlyphArrangement::getStringWidth(juce::Font(juce::FontOptions(10.f,juce::Font::bold)),word))+6);
                    if(dx+w>x+chipW-4){text(g,"+",dx,y+22,10,14,10,grey,true);break;}
                    g.setColour(ink.withAlpha(.2f));::magda::ruin::fillRoundedRectangle(g, float(dx),y+22.f,float(w),14,3);
                    text(g,word,dx,y+22,w,14,10,ink,true,juce::Justification::centred);
                    dx+=w+2;
                }
                text(g,spot(o,s),x+8,y+38,chipW-12,17,11,o["made"].toString()==selected?mint:gold,false);
                if(on){g.setColour(mint);::magda::ruin::fillRoundedRectangle(g, r.getX()+5,r.getBottom()-4,(r.getWidth()-10)*progress(),2.5f,1);}
            }
            auto pr=placeChip().toFloat();
            juce::Path frame,dashes;frame.addRoundedRectangle(pr.reduced(.5f),6);
            const float dash[]={4.f,3.f};
            juce::PathStrokeType(1.f).createDashedStroke(dashes,frame,dash,2);
            g.setColour(mint.withAlpha(.55f));g.fillPath(dashes);
            text(g,"+  Place phrase",int(pr.getX()),int(pr.getY())+6,118,24,13,mint,true,juce::Justification::centred);
            text(g,"from any section",int(pr.getX()),int(pr.getY())+28,118,20,11,grey,false,juce::Justification::centred);
        }
    } song{*this};
