    // Stable navigation, shared transport and a single task-specific inspector.
    int page=-1;
    Key* mixButton=nullptr;
    juce::ComboBox soloPicker;
    juce::Image landscape{juce::Image::RGB,912,432,true,juce::SoftwareImageType()};
    void buildLandscape(){
        juce::Graphics g(landscape);
        g.setGradientFill(juce::ColourGradient(C(0xff0f1725),0,0,C(0xff293342),0,350,false));
        g.fillAll();
        juce::Random random(413);
        g.setGradientFill(juce::ColourGradient(C(0x60ec7955),781,150,C(0x00ed8055),600,180,true));
        g.fillRect(0,0,912,356);
        for(int i=0;i<520;++i){
            g.setColour(C(0xffd9e6e7).withAlpha(random.nextFloat()*.23f));
            g.fillRect(random.nextInt(912),random.nextInt(305),1,1);
        }
        g.setGradientFill(juce::ColourGradient(C(0xfffaaf75),0,88,C(0xffa94637),0,217,false));
        g.fillEllipse(727.f,86.f,116,116);
        for(int i=0;i<24;++i){
            g.setColour(C(0x503c3847));g.fillRect(710,143+3*i,154,1+i/9);
        }
        for(int i=0;i<45;++i){
            int x=random.nextInt(920),y=102+random.nextInt(118);
            g.setColour(C(0x19ffcaa5));g.fillRect(x,y,random.nextInt(135)+10,random.nextInt(3)+1);
        }
        for(int layer=0;layer<5;++layer){
            juce::Path ridge;
            ridge.startNewSubPath(-10,360);
            float jitter=0;
            for(int x=-10;x<=925;x+=3){
                jitter=jitter*.94f+(random.nextFloat()-.5f)*4;
                float y=222+layer*29+29*std::sin(.010f*x+layer*2.8f)+14*std::sin(.025f*x+layer)+jitter;
                if(layer==0)y=juce::jmin(y,137.f+std::abs(x-718)*.52f+jitter);
                if(layer==1)y=juce::jmin(y,165.f+std::abs(x-92)*.68f+jitter);
                ridge.lineTo(float(x),y);
            }
            ridge.lineTo(925,360);ridge.closeSubPath();
            g.setColour(C(0xff374354).interpolatedWith(C(0xff0f1622),layer*.245f));g.fillPath(ridge);
            g.setColour(C(0x34faac75));g.strokePath(ridge,juce::PathStrokeType(.8f));
        }
        for(int i=0;i<78;++i){
            float x=random.nextFloat()*912,h=6+random.nextFloat()*33,y=347+random.nextFloat()*14;
            g.setColour(C(0xff0c1520));
            for(int j=0;j<4;++j){
                float w=h*(.065f+j*.035f),t=y-h+j*h*.19f;
                juce::Path p;p.addTriangle(x,t,x-w,t+h*.42f,x+w,t+h*.42f);g.fillPath(p);
            }
        }
        g.setColour(C(0xff121a27));g.fillRect(0,0,912,42);
    }
    bool basic=false;
    Key *basicTab=nullptr,*advancedTab=nullptr;
    juce::File modeFile()const{
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("MAGDA-Samurai").getChildFile("workspace-mode.txt");
    }
    Str guideChapter()const{
        if(page==4){
            const juce::StringArray chapters{"composer","arrange","compare","style","simulate","release"};
            return chapters[juce::jlimit(0,5,int(studio.data["page"]))];
        }
        if(page==3)return canon.phrases?"phrases":"canon";
        if(page==2)return "heat";
        if(page==5)return "song";
        if(page==1)return "mix";
        return basic?"start":"compose";
    }
    void openGuide(){
        auto file=home.getChildFile("Guide.html");
        if(file.existsAsFile()){
            auto url=juce::URL(file).toString(false)+"#"+guideChapter();
            if(juce::URL(url).launchInDefaultBrowser() || file.startAsProcess())return;
        }
        status.setText("Guide unavailable. Check "+file.getFullPathName(),juce::dontSendNotification);
    }
    void setBasic(bool next,bool persist){
        if(next==basic)return;
        if(page==4 && busy){status.setText("Wait for the Studio job to finish before switching views.",juce::dontSendNotification);return;}
        basic=next;
        if(basic && page==4)showPage(0);
        syncWorkspace();
        repaint();
        if(persist){
            auto file=modeFile();
            if(file.getParentDirectory().createDirectory().failed() || !file.replaceWithText(basic?"basic":"advanced"))
                status.setText("View changed for this session. Could not save the preference.",juce::dontSendNotification);
        }
    }
    void setupWorkspace(){
        auto add=[this](int p,Str id,Str label,G icon,int x,int y,int w,int h=36){
            auto* b=key(id,label,icon,x,y,w,h);b->workspace=p;return b;
        };
        scaleKey=add(-1,"UI scale","UI Scale  Fit",G::down,477,641,132,32)->as(Key::quiet);
        screenKey=add(-1,"Fullscreen","Fullscreen",G::count,617,641,118,32)->as(Key::pill,accent(2));
        add(-1,"New session","New session",G::plus,742,641,151,32)->as(Key::pill,accent(2));
        session.setBounds(0,0,1230,682);addChildComponent(session);
        for(int i=0;i<3;++i){
            scopeTabs[i]=add(-1,"Scope"+Str(i),i==0?"Analyzers":i==1?"Stereo":"Transition",G::count,34+100*i,67,98,24)->as(Key::tab);
        }
        basicTab=add(-1,"Basic","Basic",G::count,901,642,77,30)->as(Key::tab);
        advancedTab=add(-1,"Advanced","Advanced",G::count,979,642,111,30)->as(Key::tab);
        add(-1,"Guide","Guide  F1",G::count,1099,642,107,30)->as(Key::pill,accent(2))->lit=true;
        treeButton=add(-1,"Graph","Compose",G::route,192,10,100,42)->as(Key::tab);
        mixButton=add(-1,"Mixer","Mix",G::mixer,293,10,66,42)->as(Key::tab);
        songButton=add(-1,"Song","Song",G::loop,360,10,76,42)->as(Key::tab);
        labButton=add(-1,"Lab","Heat Lab",G::meter,437,10,99,42)->as(Key::tab);
        // Song replaced the Canon tab; its slot editor opens from the Song inspector.
        canonButton=add(-1,"Canon","Canon",G::grid,0,0,0,0)->as(Key::tab);
        studioButton=add(-1,"Studio","Studio",G::mixer,537,10,88,42)->as(Key::tab);
        studio.setBounds(22,202,1186,432);addChildComponent(studio);
        studioHeat.setRange(0,100,1);
        studioHeat.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        studioHeat.setBounds(970,11,90,39);
        studioHeat.getValueObject().referTo(heat.getValueObject());
        studioHeat.onValueChange=[this]{if(page==4)send("Heat");};
        addChildComponent(studioHeat);
        focus.setBounds(712,10,333,42);
        add(-1,"Export WAV","Quick WAV",G::exportFile,1063,13,143);
        transport=add(-1,"Pause","Play",G::play,705,143,116,51)->as(Key::primary);
        add(-1,"Stop","",G::stop,825,143,42,51);
        add(-1,"Context","Lead-in",G::count,871,143,63,51)->as(Key::normal,accent(4));
        notes.setVisible(false);
        roundPicker.setBounds(964,135,141,36);
        sourceTake.setBounds(1113,135,78,36);
        axis.setBounds(965,194,137,33);
        for(int i=1;i<=maxTakes;++i)howMany.addItem(Str(i),i);
        howMany.setSelectedId(3,juce::dontSendNotification);
        howMany.onChange=[this]{tree.update();syncWorkspace();repaint();};
        howMany.setName("Number of new variations");
        direction.setName("Custom style direction");
        addChildComponent(howMany);howMany.setBounds(1111,194,80,33);
        direction.setMultiLine(true,true);
        direction.setInputRestrictions(500);
        direction.setTextToShowWhenEmpty("Darker, tighter, more space...",C(0xffa6b5c5));
        direction.setColour(juce::TextEditor::backgroundColourId,C(0xff0b1219));
        direction.setColour(juce::TextEditor::textColourId,accent(2));
        addChildComponent(direction);direction.setBounds(965,274,226,48);
        depthB.setBounds(984,328,68,68);
        depthC.setBounds(1101,328,68,68);
        for(int i:{2,7}){
            addChildComponent(tree.actions[i]);
            tree.actions[i]->setBounds(965,427,226,48);
        }
        developKey=add(0,"Develop","Develop",G::route,965,483,119,39)->as(Key::normal,accent(4));
        developKey->lit=true;
        add(0,"Cancel fork","Back",G::undo,1090,483,101,39);
        add(0,"Try","Test",G::meter,1090,483,101,39);
        freedom=add(0,"Arrange","Arrange",G::mixer,965,569,132,36)->as(Key::normal,accent(2));
        generateButton=add(0,"Options","More",G::down,1103,569,88,36)->as(Key::quiet);
        for(int i=0;i<3;++i){
            auto letter=Str::charToString('A'+i);
            tracks[i]=add(1,"Play "+letter,"",G::play,31+i*304,246,40,37);
            tracks[i]->onClick=[this,i]{if(!busy)perform("Play "+Str::charToString('A'+mixFirst()+i));};
            tracks[i]->as(Key::pill,accent(i+1));
        }
        lanes.setBounds(22,303,912,249);
        heat.setBounds(112,564,60,60);
        soloPicker.addItemList({"All layers","Bed","Drums","Bass","Synth","Band","Lead","Vox","SlowMotion","Other","Transition"},1);
        soloPicker.setSelectedId(1,juce::dontSendNotification);
        soloPicker.onChange=[this]{send(soloPicker.getSelectedId()==1?Str("All"):soloPicker.getText());};
        addChildComponent(soloPicker);soloPicker.setBounds(531,578,191,34);
        add(1,"Slow motion","Slow motion",G::clock,747,575,171,39)->as(Key::pill,accent(3));
        add(1,"Edit source","Edit in MAGDA",G::pen,965,138,226,44)->as(Key::primary);
        add(1,"Original / edit","Full MAGDA mix",G::audio,965,230,226);
        partPicker.setBounds(965,277,226,35);
        add(1,"Previous group","Previous",G::undo,965,367,110,30)->as(Key::quiet);
        add(1,"Next group","Next",G::next,1081,367,110,30)->as(Key::quiet);
        add(1,"Capture mix","Refresh take audio",G::refresh,965,321,226)->as(Key::quiet);
        add(1,"Save source","Save draft",G::save,965,413,226);
        add(1,"Approve source","Approve take",G::select,965,459,226);
        add(1,"Try","Test in Heat Lab",G::meter,965,556,226,42);
        addChildComponent(lab.source);
        lab.source.setBounds(965,137,226,36);
        for(int i=0;i<6;++i)addChildComponent(lab.buttons[i]);
        lab.start->setBounds(965,184,226,45);lab.start->as(Key::primary);
        lab.song->setBounds(965,279,108,36);
        lab.slow->setBounds(1080,279,111,36);lab.slow->as(Key::pill,accent(3));
        for(int i=0;i<3;++i){
            auto* b=lab.buttons[i+2];
            b->setBounds(965,326+39*i,226,34);b->as(Key::quiet);
        }
        add(2,"Beat","Beat",G::beat,965,490,107);
        add(2,"Bar","Bar",G::marker,1082,490,109);
        add(2,"Return","Return to graph",G::route,965,566,226)->as(Key::quiet);
        variation.setBounds(965,146,226,39);
        variationName.setBounds(965,202,226,35);
        add(3,"Preview","Preview",G::play,965,251,107);
        add(3,"Branch","Fork",G::route,1080,251,111);
        add(3,"Approve saved","Approve draft",G::select,965,300,226)->as(Key::primary);
        removeButton=add(3,"Manage","Manage snapshot",G::down,965,344,226)->as(Key::quiet);
        add(3,"Test canon","Rehearse this section",G::meter,965,551,226,47)->as(Key::primary);
        add(5,"Song play","Play from here",G::play,965,184,226,45)->as(Key::primary);
        add(5,"Song previous","Previous",G::undo,965,330,110,36)->as(Key::quiet);
        add(5,"Song next","Next",G::next,1081,330,110,36)->as(Key::quiet);
        add(5,"Song canon","Edit layer slots",G::grid,965,566,226)->as(Key::quiet);
        add(5,"Song start","Start here",G::plus,965,512,226,42)->as(Key::normal,accent(4));
        add(3,"Return","Go to Compose",G::route,965,250,226,42)->as(Key::primary);
    }
    void showPage(int next){
        if(page!=next && active()){
            bool keep=next<=1 && active()>0 && active()==sourceTake.getSelectedId();
            if(!keep)send("Stop");
        }
        if(page==4 && next!=4)send("Studio Close");
        if(next==4 && page!=4){
            studio.data=juce::var();studio.note.setVisible(false);
            send("Studio Open");
        }
        if(page!=next && (next==2 || page==2))selectScope(next==2?2:audioScope);
        page=next;
        studioButton->lit=page==4;studio.setVisible(page==4);
        studioHeat.setVisible(false);
        direction.setBounds(965,274,226,48);
        tree.setVisible(page==0);lab.setVisible(page==2);canon.setVisible(page==3);song.setVisible(page==5);
        treeButton->lit=page==0;mixButton->lit=page==1;labButton->lit=page==2;canonButton->lit=false;songButton->lit=page==5||page==3;
        for(auto* b:keys)b->setVisible(b!=canonButton && (b->workspace<0||b->workspace==page));
        for(juce::Component* c:std::initializer_list<juce::Component*>{&depthB,&depthC,&howMany,&direction,&roundPicker,&axis})
            c->setVisible(page==0);
        sourceTake.setVisible(page<=1);
        sourceTake.setBounds(page==1?1119:1113,page==1?78:135,72,36);
        lanes.setVisible(page==1);heat.setVisible(page==1);partPicker.setVisible(page==1);soloPicker.setVisible(page==1);
        lab.source.setVisible(page==2);
        for(int i=0;i<6;++i)lab.buttons[i]->setVisible(page==2);
        if(page==0 && tree.origin.x==36){tree.fit();if(tree.zoom<.68f)tree.follow();}
        if(page==1){
            tree.picked.clear();
            showMix(sourceTake.getSelectedItemIndex());
            if(meters[1579]>0)send("Dynamic");
        }
        if(page==2){
            if(active()!=-4 && lab.source.getSelectedId()<=maxTakes)lab.source.setSelectedId(sourceTake.getSelectedId(),juce::dontSendNotification);
            lab.update();
        }
        if(page==3)canon.select(canon.row,heat.getValue()<30?0:heat.getValue()<65?1:2,false);
        if(page==5)song.update();
        tree.update();
        syncWorkspace();
        repaint();
    }
    bool sectionAssigned(Str section,int band)const{
        for(int i=0;i<canon.roles.size();++i)
            if(!canon.poolFor(section,band,i).isEmpty())return true;
        return false;
    }
    bool assignedBand()const{
        return sectionAssigned(canon.current(),canon.band);
    }
    void syncWorkspace(){
        basicTab->lit=basic;advancedTab->lit=!basic;
        studioButton->setVisible(!basic);
        for(auto* knob:{&depthB,&depthC})knob->setVisible(page==0 && !basic);
        axis.setVisible(page==0 && !basic);
        partPicker.setVisible(page==1 && !basic);
        if(page==0){
            direction.setBounds(965,basic?258:274,226,basic?68:48);
            howMany.setBounds(basic?1099:1111,basic?187:194,basic?92:80,33);
        }
        bool fork=page==0 && tree.picked.isNotEmpty();
        freedom->setBounds(965,569,(basic||fork)?226:132,36);
        freedom->setEnabled(!busy);
        sourceTake.setVisible(page<=1 && !fork);
        roundPicker.setVisible(page==0 && !fork);
        roundPicker.setEnabled(!busy);
        depthC.setEnabled(howMany.getSelectedId()>1);
        depthC.setAlpha(depthC.isEnabled()?1.f:.3f);
        if(page==1){
            if(expanded!=sourceTake.getSelectedItemIndex())showMix(sourceTake.getSelectedItemIndex());
            soloPicker.setSelectedId(1+int(meters[6]),juce::dontSendNotification);
        }
        bool library=ids.size()>0;
        bool assigned=page==3 && assignedBand();
        variation.setVisible(page==3 && library);
        variationName.setVisible(page==3 && library && !basic);
        int vi=variation.getSelectedItemIndex();
        bool trash=vi>=0 && deleted[vi];
        for(auto* b:keys){
            auto id=b->getName();
            if(b->workspace==3){
                bool show=id=="Return"?!library:id=="Test canon"?assigned:library;
                if(id=="Approve saved")show=library && variation.getText().startsWith("Draft");
                if(id=="Branch"||id=="Preview")show=library&&!trash;
                b->setVisible(page==3 && show);
            }
            if(id=="Manage" && basic)b->setVisible(false);
            if(id=="Beat"||id=="Bar")b->setVisible(page==2 && !basic);
            if(id=="Cancel fork")b->setVisible(fork);
            if(id=="Previous group"||id=="Next group"){
                b->setVisible(page==1 && takeCount>3);
                bool enabled=id=="Previous group"?mixFirst()>0:mixFirst()+3<takeCount;
                b->setEnabled(enabled);b->setAlpha(enabled?1.f:.32f);
            }
            if(id=="Original / edit"){
                b->as(Key::pill);b->lit=meters[1579]>0;
                b->caption="Full MAGDA mix";
            }
            if(id=="Pause"){
                bool playable=active() || (page==4?false:page==5?song.section(song.selected)["options"].size()>0:page==3?assigned:page==2?lab.start->isEnabled():true);
                b->setEnabled(playable);b->setAlpha(playable?1.f:.42f);
            }
            if(id=="Stop"){b->setEnabled(active()!=0);b->setAlpha(active()?.99f:.5f);}
            if(id=="Export WAV"){
                bool available=active() || (page<=1 && !fork);
                b->setEnabled(available);b->setAlpha(available?1.f:.4f);
            }
            if(id=="Options")b->setVisible(page==0 && !basic && tree.picked.isEmpty());
            if(id=="Try" && page==0 && b->workspace==0)b->setVisible(tree.picked.isEmpty());
            if(id=="Approve source")b->caption="Approve take "+sourceTake.getText();
            if(id=="Song start"){
                b->caption="New "+song.selected+" from R"+round+" "+sourceTake.getText();
                b->setEnabled(!busy);b->setAlpha(busy?.42f:1.f);
            }
        }
        if(page==3){
            bool populated=!canon.members.isEmpty();
            canon.member.setVisible(populated);canon.weight.setVisible(populated);
            auto selected=findEntry(canon.state,ids[vi]);
            bool approved=bool(selected["approved"])&&!trash;
            auto* roles=selected["roles"].getArray();
            bool usable=approved && (!roles || roles->contains(juce::var(canon.roles[canon.row])));
            for(auto* b:canon.buttons){
                auto id=b->getName();
                bool show=id=="Add"||id=="Primary"?approvedCount>0 && canon.available(canon.row):id=="Mix"?approvedCount>0:populated;
                if(canon.phrases && (id=="Solo"||id=="Primary"||id=="Remove"))show=false;
                b->setVisible(show);
                bool enable=id=="Add"?usable && !canon.members.contains(ids[vi]):
                            id=="Primary"?usable && (!populated||canon.members[0]!=ids[vi]):
                            id=="Mix"?assigned:true;
                b->setEnabled(enable);b->setAlpha(enable?1.f:.38f);
            }
        }
    }
    bool keyPressed(const juce::KeyPress& press) override{
        if(press.getKeyCode()==juce::KeyPress::F10Key || (press.getModifiers().isCtrlDown() &&
           (press.getKeyCode()=='0' || press.getKeyCode()==juce::KeyPress::numberPad0))){
            if(resetScale)resetScale();
            return true;
        }
        if(press.getKeyCode()==juce::KeyPress::F11Key){perform("Fullscreen");return true;}
        if(session.isVisible()){
            if(press.getKeyCode()==juce::KeyPress::escapeKey){session.setVisible(false);return true;}
            return false;
        }
        if(press.getKeyCode()==juce::KeyPress::escapeKey && screenKey->lit){perform("Fullscreen");return true;}
        if(press.getKeyCode()==juce::KeyPress::F1Key){openGuide();return true;}
        if(studio.note.hasKeyboardFocus(true)||direction.hasKeyboardFocus(true)||tree.feedback.hasKeyboardFocus(true)||variationName.hasKeyboardFocus(true)||press.getModifiers().isAnyModifierKeyDown())return false;
        int code=press.getKeyCode();
        if(code==juce::KeyPress::spaceKey){perform("Pause");return true;}
        if(code==juce::KeyPress::escapeKey){send("Stop");return true;}
        if(page<=1 && code>='A' && code<'A'+takeCount){
            if(!busy)perform("Play "+Str::charToString(code));
            return true;
        }
        return false;
    }
    struct ArrangementEditor final : juce::Component {
        SamuraiPanel& owner;
        juce::ComboBox genreBox;
        juce::Slider knobs[3];
        juce::TextButton done{"Done"},reset{"Reset"};
        ArrangementEditor(SamuraiPanel& p):owner(p){
            setSize(456,345);
            addAndMakeVisible(genreBox);
            genreBox.setEditableText(true);
            genreBox.setTextWhenNothingSelected("Inherit the parent style");
            genreBox.addItemList({"Drum and bass","Nu metal","Industrial","Synthwave","Trap","Ambient"},1);
            genreBox.setText(owner.genre,juce::dontSendNotification);
            genreBox.setBounds(18,64,420,36);
            genreBox.setTooltip("Choose a style or type your own. Custom genres use Ascend Code when generating. The tempo stays locked.");
            genreBox.onChange=[this]{save();};
            int values[]={owner.complexity,owner.growth,owner.discovery};
            const char* names[]={"Complexity","Layer growth","Sound discovery"};
            const char* tips[]={"Adjust syncopation, fills and the number of attacks in the phrase.",
                "Set a budget for new editable lanes. Zero keeps the current lineup.",
                "Increase the chance of new patches and samples on added lanes. Zero uses the current sounds."};
            for(int i=0;i<3;++i){
                auto& k=knobs[i];addAndMakeVisible(k);
                k.setName(names[i]);k.setTooltip(tips[i]);
                k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
                k.setTextBoxStyle(juce::Slider::TextBoxBelow,false,72,22);
                k.setRange(0,100,1);k.setTextValueSuffix("%");
                k.setValue(values[i],juce::dontSendNotification);
                k.setBounds(25+i*144,142,118,106);
                k.onValueChange=[this]{save();};
            }
            addAndMakeVisible(done);addAndMakeVisible(reset);
            done.setBounds(325,296,114,34);reset.setBounds(17,296,94,34);
            done.setTooltip("Keep these settings for the next generation and close.");
            reset.setTooltip("Clear genre and restore the three default values.");
            done.onClick=[this]{save();if(auto* box=findParentComponentOfClass<juce::CallOutBox>())box->dismiss();};
            reset.onClick=[this]{
                genreBox.setText({},juce::dontSendNotification);
                knobs[0].setValue(55);knobs[1].setValue(55);knobs[2].setValue(35);save();
            };
        }
        void save(){
            owner.genre=genreBox.getText().trim().substring(0,150);
            owner.complexity=int(knobs[0].getValue());owner.growth=int(knobs[1].getValue());
            owner.discovery=int(knobs[2].getValue());
            owner.freedom->caption=owner.genre.isEmpty()?"Arrange":owner.genre.substring(0,13);
            owner.freedom->repaint();
        }
        void paint(juce::Graphics& g) override{
            auto white=C(0xffedf4fa),mint=accent(2);
            metal(g,getLocalBounds().toFloat(),C(0xff273446),C(0xff0e141e),8);
            text(g,"Arrangement",18,6,260,32,22,white,true);
            text(g,"NEXT GENERATION",274,9,164,24,12,mint,true,juce::Justification::centredRight);
            text(g,"GENRE    /    Optional preset or custom direction",18,37,421,22,13,C(0xffccd7e4));
            for(int i=0;i<3;++i)
                text(g,knobs[i].getName(),10+i*144,115,145,25,14,i==2?accent(1):mint,true,juce::Justification::centred);
            text(g,"Rhythm and fills",10,249,145,22,12,white,false,juce::Justification::centred);
            text(g,"New tracks",154,249,145,22,12,white,false,juce::Justification::centred);
            text(g,"Patches + samples",298,249,145,22,12,white,false,juce::Justification::centred);
            text(g,"Auto focus  /  Studio locks apply",119,300,199,26,12,mint,false,juce::Justification::centred);
        }
    };
    void perform(Str action){
        if(action=="Arrange"){
            auto editor=std::make_unique<ArrangementEditor>(*this);
            juce::CallOutBox::launchAsynchronously(std::move(editor),freedom->getBounds(),this);
            return;
        }
        if(action.startsWith("Scope")){selectScope(action.getLastCharacters(1).getIntValue());return;}
        if(action=="New session"){requestTrack(true);return;}
        if(action=="UI scale"){if(chooseScale)chooseScale();return;}
        if(action=="Fullscreen"){if(toggleScreen)toggleScreen();return;}
        if(action=="Guide"){openGuide();return;}
        if(action=="Basic"||action=="Advanced"){setBasic(action=="Basic",true);return;}
        if(action=="Studio"){if(page!=4 && !busy)showPage(4);return;}
        if(page==4 && busy && (action=="Mixer"||action=="Graph"||action=="Lab"||action=="Canon"||action=="Song"))return;
        if(action=="Song"){showPage(5);return;}
        if(action=="Song play"){song.play(song.selected);return;}
        if(action=="Song start"){tree.startPart(song.selected,round+":"+sourceTake.getText());return;}
        if(action=="Song previous"||action=="Song next"){song.cycle(song.selected,action=="Song next"?1:-1);return;}
        if(action=="Song canon"){
            canon.section.setSelectedItemIndex(juce::jmax(0,canon.names.indexOf(song.selected)));
            showPage(3);return;
        }
        if(action=="Develop"){
            bool saved=tree.picked.isNotEmpty();
            tree.developMenu(saved?tree.picked:round,sourceTake.getSelectedItemIndex(),saved);return;
        }
        if(action=="Cancel fork"){tree.picked.clear();if(active()==-5)send("Stop");tree.update();syncWorkspace();return;}
        if(action=="Previous group"||action=="Next group"){
            auto i=mixFirst()+(action=="Next group"?3:-3);
            if(i>=0 && i<takeCount)sourceTake.setSelectedId(i+1);
            return;
        }
        if(action=="Original / edit" && active()!=sourceTake.getSelectedId()){
            send("MonitorMix "+sourceTake.getText());return;
        }
        if(action=="Branch"){tree.picked=ids[variation.getSelectedItemIndex()];showPage(0);return;}
        if(action=="Graph"||action=="Return"){showPage(0);return;}
        if(action=="Mixer"){showPage(1);return;}
        if(action=="Lab"){showPage(2);return;}
        if(action=="Canon"){showPage(3);return;}
        if(action=="Try"||action=="Test canon"){
            bool assignment=action=="Test canon";
            showPage(2);
            lab.source.setSelectedId(assignment?101:sourceTake.getSelectedId(),juce::dontSendNotification);
            lab.selected=assignment?canon.current():sectionTarget;
            lab.update();
            lab.start->triggerClick();return;
        }
        if(action=="Pause"&&!active()){
            if(page==4)return;
            if(page==2){if(lab.start->isEnabled())lab.start->triggerClick();return;}
            if(page==5){song.play(song.selected);return;}
            if(page==3){
                if(!assignedBand())status.setText("No phrases at this heat. Choose a populated cell or add an approved source.",juce::dontSendNotification);
                else canon.buttons[1]->triggerClick();
                return;
            }
            if(page==0 && tree.picked.isNotEmpty()){
                variation.setSelectedItemIndex(ids.indexOf(tree.picked),juce::dontSendNotification);
                send("Preview");return;
            }
            send("Play "+sourceTake.getText());return;
        }
        if(action=="Options"||action=="Manage"){
            juce::PopupMenu menu;
            if(action=="Options" && tree.picked.isNotEmpty())return;
            if(action=="Options"){
                menu.addSectionHeader("Current take    /    "+sourceTake.getText());
                menu.addItem(1,"Generate "+howMany.getText()+" fresh");
                menu.addItem(2,"Save selected take as draft");
                menu.addItem(3,"Edit selected take in MAGDA");
                menu.addSeparator();
                menu.addItem(4,"Generate from feedback");
                menu.addItem(5,"Reject round");
                menu.addSeparator();
                menu.addItem(6,"Open round folder");
                menu.addItem(10,"ACE Music / Audition and re-voice");
            }else{
                menu.addSectionHeader("Library    /    "+variation.getText());
                menu.addItem(7,"Rename using name field");
                menu.addItem(8,"Duplicate snapshot");
                menu.addSeparator();
                menu.addItem(9,deleted[variation.getSelectedItemIndex()]?"Restore snapshot":"Move to trash");
            }
            auto safe=juce::Component::SafePointer<SamuraiPanel>(this);
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(action=="Options"?generateButton:removeButton),[safe](int i){
                if(!safe||i<1)return;
                if(i==10){
                    auto take=safe->root.getChildFile("rounds").getChildFile(safe->round).getChildFile(safe->sourceTake.getText());
                    auto script=safe->home.getChildFile("ace_studio.py");
                    juce::Process::openDocument("pythonw.exe",script.getFullPathName().quoted()+" "+take.getFullPathName().quoted());
                    return;
                }
                const juce::StringArray ops{"Generate","Save source","Edit source","Generate","Reject all","Open round","Rename","Duplicate","Delete"};
                safe->perform(ops[i-1]);
            });return;
        }
        if(action=="Edit source"){openTake(sourceTake.getText());return;}
        if(action=="Approve source"||action=="Save source")action=action.upToFirstOccurrenceOf(" ",false,false)+" "+sourceTake.getText();
        if(action=="Delete"&&deleted[variation.getSelectedItemIndex()])action="Restore";
        if(action.startsWith("Play ")){
            int i=int(action.getLastCharacter())-'A';
            showMix(i);
            tree.picked.clear();
            if(active()==i+1)action="Pause";
        }
        if(action.startsWith("Prefer ")||action=="Export WAV"||action=="Generate"||action.startsWith("Approve ")||action.startsWith("Save "))observeProject(true);
        send(action);
    }
    // JUCE does not bounds-check var[] in Release; Studio data is empty until the player answers.
    static Str at(const juce::var& v,int i){return v.isArray() && i<v.size()?v[i].toString():Str();}
    void headingStudio(juce::Graphics& g,const juce::var& d){
        text(g,at(d,1),966,96,226,32,22,accent(2),true);
        if(int(studio.data["page"])==0){
            text(g,"STYLE DIRECTION",966,129,220,17,12,C(0xffb3c2ce),true);
        }else{
            text(g,at(d,2),966,137,225,25,15,C(0xffb3c2ce),true);
            g.setColour(C(0xff384759));g.fillRect(966,177,221,2);
            g.setColour(accent(2));g.fillRect(966,177,(int(studio.data["page"])+1)*36,2);
        }
    }
    void drawInspector(juce::Graphics& g){
        C pale(0xffedf2f6),grey(0xffb3c2ce),mint=accent(2),gold(0xffffbc75);
        auto label=[&](Str s,int y){text(g,s,966,y,225,21,13,grey,true);};
        auto line=[&](int y){g.setColour(C(0xff364150));g.drawHorizontalLine(y,965,1191);};
        auto hint=[&](Str s,int y){text(g,s,966,y,226,21,14,grey);};
        auto heading=[&](Str s){text(g,s,966,77,227,33,23,pale,true);};
        if(page==4){
            auto& d=studio.data["detail"];
            label(busy?Str("WORKING..."):(d.isArray()?at(d,0).toUpperCase():Str("LOADING STUDIO")),73);
            headingStudio(g,d);
        }else if(page==0){
            heading(tree.picked.isEmpty()?"Next iteration":"Fork snapshot");
            if(tree.picked.isEmpty())label("ROUND                           TAKE",112);
            else {
                auto v=findEntry(canon.state,tree.picked);
                label("SOURCE    /    R"+v["round"].toString()+" "+v["letter"].toString(),112);
                text(g,v["name"].toString(),966,134,225,36,17,mint,true);
            }
            if(basic){
                label("NEW TAKES",193);
                label("STYLE DIRECTION",232);
                line(343);
                text(g,axis.getText()+"   /   "+Str(int(depthB.getValue()))+"%"+(howMany.getSelectedId()>1?" to "+Str(int(depthC.getValue()))+"%":Str()),966,351,224,23,15,mint,true);
                hint("Change depth in Advanced",377);

            }else{
            label("FOCUS                         VARIATIONS",172);
            auto l=sourceTake.getText();
            auto& d=tree.advice["takes"][juce::Identifier(l)];
            auto suggestion=d["axis"].toString();
            if(suggestion.isEmpty())suggestion="Hook";
            text(g,tree.picked.isNotEmpty()?Str("From saved instruments and mix"):axis.getSelectedId()==1?suggestion+"   /   "+(int(tree.advice["ratings"])?d["why"].toString():Str("No ratings yet")):Str("Manual focus"),966,228,225,21,13,mint);

            label("STYLE DIRECTION",251);
            for(int j=0;j<2;++j){
                int x=962+j*118;
                bool feral=j && depthC.getValue()>100;
                text(g,j&&!depthC.isEnabled()?Str("OFF"):Str(j?feral?"FERAL   ":"WILD   ":"CLOSE   ")+Str(int((j?depthC:depthB).getValue()))+"%",x,395,111,24,14,j&&!depthC.isEnabled()?grey:feral?C(0xffff6f61):accent(j+2),true,juce::Justification::centred);
            }
            }
            int bars=tree.lengthFor(sectionTarget);
            hint(tree.picked.isEmpty()?sectionTarget+"   /   "+Str(int(heat.getValue()))+"%   /   "+howMany.getText()+" new"+(bars?"   /   "+Str(bars)+(bars==1?" bar":" bars"):Str()):Str("Develop a saved take"),532);

        }else if(page==1){
            heading("Mix   /   Take");
            hint("R"+round+"    /    "+(takeCount>3?Str(mixFirst()+1)+" - "+Str(juce::jmin(mixFirst()+3,takeCount))+" of ":Str())+Str(takeCount)+(takeCount==1?" take":" takes"),107);
            line(201);label("PREVIEW ONLY",205);line(316);
            if(basic)hint("Move heat to hear layers.",279);
            if(takeCount<=3){line(376);label("SNAPSHOT",385);}
            if(approvedTake[expanded])hint("An earlier version is approved.",499);
        }else if(page==2){
            heading("Rehearsal");label("PREVIEW SOURCE",112);
            auto section=lab.sections[sectionNames.indexOf(lab.selected)];
            text(g,section["role"].toString()+"   /   "+section["bars"].toString()+" bars",966,228,225,17,13,mint,true);
            line(248);label("SCENE",251);line(451);
            if(basic){
                hint("Raise heat to trigger a build.",468);
                hint("Lower it for a breakdown.",491);
                hint("Listen through the bar line.",514);
            }else label("EVENT CUES",461);
        }else if(page==5){
            heading("Song");
            auto s=song.section(song.selected);
            int n=s["options"].size();
            bool live=song.live();
            label(live?"PLAYING":"START",112);
            text(g,live?song.info["now"].toString()+"   /   bar "+song.info["bar"].toString()+" of "+song.info["bars"].toString():song.selected,966,134,225,36,19,mint,true);
            line(240);label("PHRASE FOR "+song.selected.toUpperCase(),246);
            text(g,!n?Str("None yet"):Str(song.pickIndex(s)+1)+" of "+Str(n)+"   /   "+song.pickName(s),966,270,225,48,14,n?pale:grey,true,juce::Justification::topLeft);
            if(s["via"].toString().isNotEmpty() && s["via"].toString()!=song.selected)hint("Borrowed from "+s["via"].toString(),376);
            line(410);label(live?"NEXT":"SONG ORDER",416);
            hint(live?song.info["next"].toString()+"   /   "+song.info["why"].toString():Str("Template order, skipping gaps"),440);
            if(basic)hint("Double-click a section to play.",470);
            label("NEW ROOT FOR THIS SECTION",488);
        }else if(page==3){
            heading("Library");
            hint(Str(approvedCount)+" approved    /    "+Str(count)+" saved",110);
            if(basic && ids.size()){
                hint("Preview before assigning.",207);
                hint("Advanced has snapshot tools.",348);
            }
            if(ids.isEmpty()){
                line(150);
                label("NO SNAPSHOTS YET",166);
                hint("Approve a take in Compose",193);
                hint("to assign it to the score.",214);
            }
            line(407);label("SELECTED SLOT",425);
            if(ids.size()){
                auto v=findEntry(canon.state,ids[variation.getSelectedItemIndex()]);
                auto* roles=v["roles"].getArray();
                Str msg=bool(v["deleted"])?"Restore to use this source":!bool(v["approved"])?"Approve to assign this draft":
                    roles && !roles->contains(juce::var(canon.roles[canon.row]))?"No "+canon.roles[canon.row]+" in this source":
                    canon.members.contains(v["id"].toString())?Str("Already in this slot"):Str("Available to add");
                text(g,msg,966,380,225,24,14,mint,true);
            }
            text(g,canon.current()+"   /   "+canon.roles[canon.row],966,449,224,28,18,pale,true);
            text(g,Str(canon.members.size())+" approved   /   "+Str(canon.band==0?"Low":canon.band==1?"Mid":"High")+" heat",966,478,224,25,15,gold,true);
        }
    }
    void drawMix(juce::Graphics& g){
        for(int k=0;k<3;++k){
            int i=mixFirst()+k;if(i>=takeCount)break;
            int x=22+mixWidth()*k;
            juce::var overview;
            for(auto& n:tree.nodes)if(n.id==round)overview=n.waves[i];
            auto col=accent(i+1);
            well(g,float(x),205,float(mixWidth()-6),88);
            bool chosen=i==expanded;
            if(chosen){g.setColour(col);g.drawRoundedRectangle(x+1.f,206,float(mixWidth()-8),86,6,1.6f);}
            text(g,Str::charToString('A'+i),x+20,211,32,34,23,col,true);
            for(int j=0;j<300;++j){
                float h=juce::jmax(.8f,(i<3?meters[100+300*i+j]:(overview.size()?float(overview[j*overview.size()/300]):0.f))*28);
                g.setColour(col.withAlpha(chosen?.97f:.58f));
                float step=mixWaveWidth()/300.f;
                g.fillRect(x+61+j*step,249.f-h,juce::jmax(.9f,step*.86f),h*2);
            }
            if(active()==i+1 && meters[3]>0){
                g.setColour(C(0xfffafafa));g.drawVerticalLine(x+61+int(mixWaveWidth()*meters[2]/meters[3]),217,281);
            }
        }
        well(g,22,560,912,69);
        text(g,"HEAT",37,571,70,19,12,C(0xffbec9d1),true);
        text(g,Str(int(heat.getValue()))+"%",37,590,76,27,21,C(0xffffba72),true);
        for(int i=0;i<38;++i){
            g.setColour(i*100<heat.getValue()*38?accent(i<12?2:i<25?3:1):C(0xff2c3643));
            g.fillRect(189+i*7,588,5,13);
        }
        text(g,"SOLO",473,578,57,34,13,C(0xffbec9d1),true);
    }
    juce::File home=root;
    Str trackId="main",tempoText;
    juce::ComboBox soundtrack;
    juce::StringArray trackIds;
    void listTracks(){
        for(int i=0;i<sectionNames.size();++i)
            partPicker.setItemEnabled(101+i,root.getChildFile("score").getChildFile(sectionNames[i]).findChildFiles(juce::File::findFiles,false,"*.wav").size()>0);
        trackIds.clear();
        soundtrack.clear(juce::dontSendNotification);
        auto add=[this](juce::File dir,Str id){
            auto title=juce::JSON::parse(dir.getChildFile("state.json"))["track"].toString();
            if(title.isEmpty())return;
            trackIds.add(id);
            soundtrack.addItem(title,trackIds.size());
        };
        add(home,"main");
        for(auto f:home.getChildFile("tracks").findChildFiles(juce::File::findDirectories,false))
            if(f.getFileName().length()==32)add(f,f.getFileName());
        soundtrack.addSeparator();
        soundtrack.addItem("+ New session...",100000);
        soundtrack.setSelectedItemIndex(trackIds.indexOf(trackId),juce::dontSendNotification);
        auto data=juce::JSON::parse(root.getChildFile("state.json"));

        tempoText=data["tempo"].toString()+" BPM   /   "+data["key"].toString();
    }
    struct SessionPanel final : juce::Component {
        SamuraiPanel& owner;
        juce::TextEditor title;
        juce::ComboBox source;
        Key browse{"Browse","Browse",G::down}, ratings{"Ratings","Ratings + winners",G::select},
            targets{"Targets","Fixed style targets",G::select},cancel{"Cancel","Cancel",G::undo},
            create{"Create","Create session",G::plus};
        std::unique_ptr<juce::FileChooser> chooser;
        Str path,error,track,baseRound;
        int votes=0,fixed=0;
        explicit SessionPanel(SamuraiPanel& p):owner(p){
            title.setInputRestrictions(60);
            title.setTextToShowWhenEmpty("Soundtrack name",C(0xff99adbe));
            title.setBounds(332,181,566,38);
            title.setColour(juce::TextEditor::backgroundColourId,C(0xff0c1520));
            title.setColour(juce::TextEditor::textColourId,C(0xfff3f6fc));
            title.setFont(juce::Font(juce::FontOptions(17.f)));
            addAndMakeVisible(title);
            source.setBounds(332,261,438,38);
            addAndMakeVisible(source);
            for(auto* b:{&browse,&ratings,&targets,&cancel,&create})addAndMakeVisible(b);
            browse.setBounds(782,261,116,38);
            ratings.setBounds(332,393,275,42);targets.setBounds(623,393,275,42);
            cancel.setBounds(540,530,136,44);create.setBounds(689,530,209,44);
            create.as(Key::primary);
            ratings.as(Key::pill);targets.as(Key::pill);
            source.onChange=[this]{update();};
            title.onTextChange=[this]{update();};
            title.onEscapeKey=[this]{setVisible(false);};
            title.onReturnKey=[this]{submit();};
            for(auto* b:{&ratings,&targets})b->onClick=[this,b]{b->lit=!b->lit;update();};
            cancel.onClick=[this]{setVisible(false);};
            create.onClick=[this]{submit();};
            browse.onClick=[this]{
                chooser=std::make_unique<juce::FileChooser>("Choose a MAGDA project",juce::File(),"*.mgd");
                auto safe=juce::Component::SafePointer<SessionPanel>(this);
                chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,
                    [safe](const juce::FileChooser& fc){
                        if(safe && fc.getResult().existsAsFile()){safe->path=fc.getResult().getFullPathName();safe->update();}
                    });
            };
        }
        void open(bool interactive=true){
            track=owner.trackId;baseRound=owner.round;
            path.clear();title.clear();ratings.lit=targets.lit=false;
            auto data=juce::JSON::parse(owner.root.getChildFile("state.json"));
            auto config=juce::JSON::parse(owner.root.getChildFile("studio.json"));
            juce::StringArray rated;
            if(auto* events=data["history"].getArray())for(auto& e:*events)if(e.hasProperty("verdict")){
                auto id=e["round"].toString()+":"+e["letter"].toString();
                rated.removeString(id);if(int(e["verdict"]))rated.add(id);
            }
            votes=rated.size()+data["inheritedRatings"].size()+config["duels"].size();
            auto* dna=config["dna"].getDynamicObject();
            fixed=dna?dna->getProperties().size():0;
            ratings.caption="Ratings + winners   ("+Str(votes)+")";
            targets.caption="Fixed style targets   ("+Str(fixed)+")";
            ratings.setEnabled(votes>0);targets.setEnabled(fixed>0);
            ratings.setAlpha(votes?.99f:.48f);targets.setAlpha(fixed?.99f:.48f);
            source.clear(juce::dontSendNotification);
            source.addItem("New music   /   Import a MAGDA project",1);
            source.addItem("Original takes   /   First round",2);
            source.addItem("Current takes   /   R"+baseRound,3);
            source.setSelectedId(1,juce::dontSendNotification);
            update();setVisible(true);toFront(false);
            if(interactive)title.grabKeyboardFocus();
        }
        void update(){
            bool file=source.getSelectedId()==1;
            browse.setVisible(file);source.setSize(file?438:566,38);
            auto name=title.getText().trim();
            error.clear();
            for(int i=0;i<owner.trackIds.size();++i)if(name.equalsIgnoreCase(owner.soundtrack.getItemText(i)))
                error="That soundtrack name is already in use.";
            bool ready=name.isNotEmpty() && error.isEmpty() && (!file || path.isNotEmpty());
            create.setEnabled(ready);create.setAlpha(ready?1.f:.4f);repaint();
        }
        void submit(){
            if(!create.isEnabled())return;
            if(owner.busy || ProjectManager::getInstance().isDirty() || owner.trackId!=track || owner.round!=baseRound){
                error="Save edits, wait for rendering and reopen New session.";repaint();return;
            }
            juce::DynamicObject::Ptr options=new juce::DynamicObject();
            options->setProperty("start",source.getSelectedId()==1?"project":source.getSelectedId()==2?"original":"current");
            options->setProperty("project",path);
            options->setProperty("ratings",ratings.lit);
            options->setProperty("targets",targets.lit);
            owner.send("TrackNew "+title.getText().trim(),{},juce::var(options.get()));
            setVisible(false);
        }
        void paint(juce::Graphics& g)override{
            g.fillAll(C(0xb0040910));
            metal(g,{300,77,630,530},C(0xff283847),C(0xff111c27),15);
            auto mint=accent(2),paper=C(0xfff4f5ec),dim=C(0xffbccedc);
            text(g,"New session",332,93,550,41,27,paper,true);
            text(g,"SOUNDTRACK NAME",332,151,560,23,13,mint,true);
            text(g,"STARTING MUSIC",332,232,560,23,13,mint,true);
            auto detail=source.getSelectedId()==1?(path.isEmpty()?Str("Choose a .mgd with accessible samples. The original stays intact."):juce::File(path).getFileName()):
                Str("Copy editable takes, instruments, effects and automation into Round 001.");
            text(g,detail,332,303,566,26,14,dim);
            text(g,"OPTIONAL   /   LEARN FROM   "+owner.soundtrack.getText(),332,356,566,25,14,mint,true);
            text(g,ratings.lit || targets.lit?"Selected learning is copied once. Future preferences stay independent.":"No learning carried over. Each new soundtrack learns independently.",332,443,566,24,14,dim);
            text(g,"Fresh graph, empty Canon and no approvals. Your other sessions stay intact.",332,466,566,24,14,dim);
            text(g,error,332,494,566,24,14,C(0xffffae8b),true);
        }
    };
    SessionPanel session{*this};
    void requestTrack(bool fresh=false){
        int selected=fresh?100000:soundtrack.getSelectedId();
        soundtrack.setSelectedItemIndex(trackIds.indexOf(trackId),juce::dontSendNotification);
        if(busy || ProjectManager::getInstance().isDirty()){
            status.setText(busy?"Wait for rendering to finish.":"Save your MAGDA edits before changing tracks.",juce::dontSendNotification);
            return;
        }
        if(selected==100000){
            session.open();
        }else if(selected>0 && selected<=trackIds.size())send("TrackOpen "+trackIds[selected-1]);
    }
    void loadTrack(){
        auto id=juce::JSON::parse(mailbox.getChildFile("track.data"))["id"].toString();
        if(id.isEmpty()||id==trackId)return;
        if(id!="main"&&(id.length()!=32||!id.containsOnly("0123456789abcdef")))return;
        auto dir=id=="main"?home:home.getChildFile("tracks").getChildFile(id);
        if(!dir.getChildFile("state.json").existsAsFile())return;
        session.setVisible(false);root=dir;trackId=id;studio.note.clear();studio.noteText[0]=studio.noteText[1]=Str();studio.data=juce::var();if(page==4)page=-1;
        home.getChildFile("active-track.txt").replaceWithText(trackId);
        modified=juce::Time();lastRevision.clear();lastEditorPath.clear();publishedRevision.clear();
        howMany.setSelectedId(3,juce::dontSendNotification);tree.picked.clear();tree.lastRound.clear();tree.refs.clear();styleDrafts.clear();creativeDrafts.clear();loadCreative({});direction.clear();tree.pendingOp.clear();tree.pendingRound.clear();canon.phrases=false;tree.feedback.clear();tree.advice=juce::var();
        tree.origin={36,100};
        sourceTake.setSelectedId(1,juce::dontSendNotification);
        axis.setSelectedId(1,juce::dontSendNotification);
        heat.setValue(25,juce::dontSendNotification);
        depthB.setValue(20,juce::dontSendNotification);
        depthC.setValue(80,juce::dontSendNotification);
        lab.selected="Intro";lab.source.setSelectedId(1,juce::dontSendNotification);
        canon.section.setSelectedItemIndex(canon.names.indexOf("Low"),juce::dontSendNotification);
        canon.row=0;canon.band=0;
        heatCount=0;heldPeaks.fill(0);
        history.clear(history.getBounds(),C(0xff060c0f));
        listTracks();refreshLibrary();showPage(0);
    }
