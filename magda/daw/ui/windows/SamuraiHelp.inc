    // One impact vocabulary for native controls and the Python-driven Studio canvas.
    struct Help {
        Str scope,body,kind="Action",title;
    };
    static C impactInk(const Str& s){
        if(s=="Preview" || s=="Quick WAV")return C(0xff8eceff);
        if(s=="Game stems" || s=="Release" || s=="Canon")return accent(2);
        if(s=="Master" || s=="Arrangement")return accent(4);
        if(s=="Next round" || s=="Take" || s=="Source cache")return C(0xffc2b5ff);
        if(s=="Unreal draft")return accent(1);
        return C(0xffbfcede);
    }
    // A pencil: this take, or this lane, was edited by hand in MAGDA.
    static void editMark(juce::Graphics& g,float x,float y){
        juce::Path p;
        p.addRectangle(-1.6f,-8.f,3.2f,6.f);
        p.addTriangle(-1.6f,-1.2f,1.6f,-1.2f,0.f,2.2f);
        g.setColour(C(0xff131923));g.fillEllipse(x-1.5f,y-1.5f,12,12);
        g.setColour(C(0xffffc37e));
        g.fillPath(p,juce::AffineTransform::rotation(.72f).translated(x+3.2f,y+8.2f));
    }
    static void switchGlyph(juce::Graphics& g,float x,float y,bool on,C ink,float scale=1.f){
        g.setColour(on?ink:C(0xff516173));
        ::magda::ruin::fillRoundedRectangle(g, x,y,24*scale,13*scale,6.5f*scale);
        g.setColour(on?C(0xff102330):C(0xfff1f6fc));
        g.fillEllipse(x+(on?13:2)*scale,y+2*scale,9*scale,9*scale);
    }
    static bool isSwitch(const Str& id){
        return id=="Fullscreen" || id=="More" || id=="Less" || id=="Ratings" || id=="Targets" || id=="Slow motion" ||
               id=="Original / edit" || id=="Decay" || id=="Song 1/2" || id=="Phrases";
    }
    static Help buttonHelp(Str id){
        if(id.startsWith("Play "))return {"Preview","Listen to this take, or pause it if already playing. Switching takes keeps your place. Use Edit to change the project."};
        if(id=="Previous group"||id=="Next group")return {"View","Move between groups of three takes in this round. Check the letter on each waveform before listening or editing."};
        if(id=="Develop")return {"Next round","Write new parts from this source. Choose an intensity change, a phrase relationship such as an answer, reprise or countermelody, a feel, or a form such as a build, chorus, bridge, solo or ending. The first extra pin guides a build or breakdown. Count, depth, style and locks apply. Approve to assign.","Menu","Develop"};
        if(id=="Pause")return {"Preview","Start the selected source, pause, or resume from the playhead. Space controls playback outside text fields. Choose a Studio audition first."};
        if(id=="Stop")return {"Preview","Stop playback, release all ringing tails and reset the playhead. Escape also stops playback outside text fields."};
        if(id=="Export WAV")return {"Quick WAV","Save a stereo listening copy of the current buffer or loop. Heat, full mix, solo and Slow FX can affect it. Live loops exclude exit tails. No release or game asset changes."};
        if(id=="Scope0")return {"View","Inspect spectrum peaks, frequency history and stereo phase. These meters read the audition signal without processing it."};
        if(id=="Scope1")return {"View","Compare left and right waveforms, energy differences and channel balance. This display cannot change stereo width or pan."};
        if(id=="Scope2")return {"View","Follow the active Heat Lab route, bar grid, heat history and exit tails. Run a rehearsal to start the clock."};
        if(id=="Graph"||id=="Return")return {"View","Return to the composition graph. Pick a parent, pin references and branch. Changing workspaces can stop playback."};
        if(id=="Mixer"||id=="Lanes")return {"View","Open the selected take and its instrument lanes. Monitoring controls affect listening. Edit in MAGDA changes the source."};
        if(id=="Lab"||id=="Try"||id=="Test canon")return {"Preview","Rehearse live transitions and layer combinations. Song, heat, queued sections and cues here never rewrite the arrangement or game files."};
        if(id=="Song")return {"Preview","See every section of the template as one song. Each card stacks one sheet per phrase; the strip lists the selected section's phrases, where each was made or placed, and which one is playing. Place a phrase from any section with + Place phrase; x takes a placed phrase out."};
        if(id=="Song play")return {"Preview","Play the song from the selected section in template order. Sections with nothing to play are skipped. While playing, this queues the section for the next bar."};
        if(id=="Song previous"||id=="Song next")return {"Preview","Choose which approved phrase plays in the selected section. A pick for the playing section swaps in on the next bar. Canon and builds are unchanged."};
        if(id=="Song start")return {"Next round","Start a new root in the graph for this section, seeded from the take selected in Compose. It renders in the background like any branch. Nothing is approved."};
        if(id=="Song canon")return {"Canon","Open the per-layer slot editor for this section: heat bands, weights and primaries. Placing whole phrases happens on the Song strip."};
        if(id=="Canon")return {"Canon","Inspect saved approvals by section, heat band and layer. Changes to assignments can affect future builds using Canon."};
        if(id=="Studio")return {"View","Open generation rules, arrangement, comparison, style, tests and local release tools. Hover over individual controls for output details."};
        if(id=="Basic"||id=="Advanced")return {"View","Switch the workspace layout. Basic hides Studio and fine controls. Existing settings still apply. This choice is remembered between sessions."};
        if(id=="Arrange")return {"Next round","Choose a genre and adjust rhythm complexity, layer growth and sound discovery. Applies to Branch and Develop. Zero growth keeps existing lanes. Zero discovery reuses current sounds."};
        if(id=="UI scale")return {"View","Size labels, controls and graph nodes while the workspace continues to fit the window. F10 resets to 100%. Saved on this PC."};
        if(id=="Fullscreen")return {"View","Fill this monitor with the panel. Press F11 again or Escape to restore the previous window. The title bar also supports normal maximising."};
        if(id=="Guide")return {"View","Open the offline guide for this workspace. Press F1 for the same help. No audio settings change."};
        if(id=="New session")return {"Session","Start a separate soundtrack from a project or a round. Save MAGDA edits first. Learning transfer is optional and approval history stays separate."};
        if(id=="Browse")return {"Session","Choose a MAGDA project. Enable a loop of 1 to 64 whole bars from beat zero for a custom take length. Otherwise the default is four bars."};
        if(id=="Ratings")return {"Session","Copy numerical preferences and comparison winners once into the new session. No approval or source history is transferred. Zero means none are available."};
        if(id=="Targets")return {"Session","Copy manually fixed style targets once. Future changes stay independent. Zero means no targets are fixed on the source."};
        if(id=="Cancel")return {"View","Close this dialog without creating a session. Your current soundtrack stays open."};
        if(id=="Create")return {"Session","Create an independent Round 001 with empty Canon. Enter a unique title and choose starting music first. MAGDA keeps the previous editor open."};
        if(id=="More")return {"Next round","Like this take to favor similar musical features across this soundtrack, including Wild takes. Replaces a dislike. Click again to clear. This neither approves nor generates music."};
        if(id=="Less")return {"Next round","Dislike this take to steer future choices away from its features. Replaces a like. Click again to clear. The take stays available and its approval status stays unchanged."};
        if(id=="Prefer")return {"Next round","Record the selected parent as preferred and generate the requested number of new editable takes. References and direction guide this branch. Approval is separate."};
        if(id=="Back")return {"Session","Return to the preceding round in your history. Existing branches, approvals and exported versions remain available."};
        if(id=="Branch")return {"Next round","Generate new editable variations from the selected snapshot. The saved source stays intact."};
        if(id=="Cancel fork")return {"View","Leave snapshot mode and return to the current round without creating a branch."};
        if(id=="Options")return {"Session","Choose an action for this round. Generate creates takes, Save makes a draft, Edit opens MAGDA, and Generate from feedback uses the written notes."};
        if(id=="Edit"||id=="Edit source")return {"Take","Open the exact take in MAGDA. Saved project edits affect refreshed source audio. Approve a new snapshot and rebuild to deliver a revision."};
        if(id=="Revise")return {"Next round","Make new takes from this take with your note applied. A dislike stays recorded and still steers ranking. Nothing is approved."};
        if(id=="Approve"||id=="Approve source"||id=="Approve saved")return {"Canon","Save an approved snapshot for future assignments. Compatible layers join this round's section and heat pool. Existing releases stay frozen until you build another version."};
        if(id=="Save source")return {"Session","Save a recoverable draft snapshot of the take. Drafts cannot supply release stems until explicitly approved."};
        if(id=="Original / edit")return {"Preview","Monitor the full MAGDA render instead of the heat-filtered mix. This clears solo. Moving heat restores dynamic playback. Quick WAV follows the monitored mix."};
        if(id=="Context")return {"Preview","Lead-in. Each take plays after the last bars of the take it grew from, then loops as that pair, so a drop is heard out of its build. Turn it off to loop the take alone."};
        if(id=="Slow motion")return {"Preview","Audition the SlowMotion layer. Quick WAV can capture it. This leaves section stems and the Unreal parameter gate unchanged."};
        if(id=="Capture mix")return {"Source cache","Refresh the full mix and instrument renders from this take. Save DAW edits first. Existing approved snapshots are independent."};
        if(id.endsWith(" group"))return {"View","Show another group of takes in this round. Select a waveform to hear it."};
        if(id=="Run")return {"Preview","Start or restart the selected section using the chosen source. If unavailable, select a populated starting section or a sketch."};
        if(id=="Song 1/2")return {"Preview","Switch the requested Heat Lab route between Song 1 and Song 2. The next eligible transition follows that route. The active soundtrack stays the same."};
        if(id=="Explore"||id=="Combat"||id=="Outro")return {"Preview","Request this musical destination in the current rehearsal. The router waits for the appropriate boundary. No game routing rules are saved."};
        if(id=="Beat"||id=="Bar")return {"Preview","Trigger the local event cue during rehearsal. It does not add a cue to the master or assign an Unreal stinger."};
        if(id=="Decay")return {"Preview","Switch automatic heat decay on or off during a run. Off holds the requested floor. This has no effect on game heat rules."};
        if(id=="Pulse")return {"Preview","Temporarily raise rehearsal heat by 15 points and listen to the response. This never changes section gates."};
        if(id=="Preview")return {"Preview","Listen to the selected snapshot without changing the primary, weights or assignments."};
        if(id=="Manage")return {"Session","Rename, duplicate, trash or restore a snapshot. Trashed material is excluded from active pools. Check assignments again before building."};
        if(id=="Phrases")return {"View","Switch between the Canon grid and phrase list. Listen to individual alternatives and inspect their weights for this slot."};
        if(id=="Solo"||id=="Mix")return {"Preview","Audition the selected layer alone or hear the primary mix. These are listening actions. They do not change which phrases are approved."};
        if(id=="Add")return {"Canon","Add the approved Library source to this section, heat band and layer. Keep the current primary if one exists. Weighted builds can select the new member."};
        if(id=="Primary")return {"Canon","Make this source the default for this slot. Future Primary builds use it. This does not set its probability in Weighted mode."};
        if(id=="Remove")return {"Canon","Unassign this pool member from the current slot. Its snapshot remains in the Library. Check the new primary and any missing coverage."};
        if(id=="Weight")return {"Canon","Commit this member's relative weight. Weighted auditions and future Weighted builds use the new odds. Primary playback is unchanged."};
        return {};
    }
    Help helpAt(juce::Point<int> pt){
        auto* c=getComponentAt(pt);
        if(!c)return {};
        auto inside=[c](juce::Component& t){return c==&t || t.isParentOf(c);};
        for(auto* cursor=c;cursor && cursor!=this;cursor=cursor->getParentComponent()){
            if(auto* k=dynamic_cast<Key*>(cursor)){
                auto id=k->getName();
                auto h=buttonHelp(id);
                if(id=="Branch" && k->workspace==3)
                    h={"Next round","Open Compose with this saved snapshot as the parent. Set direction and quantity there before generating children."};
                if(id=="Prefer" && tree.actions[1]->lit)h.body="Use this parent without changing your dislike. The vote still steers future ranking away from its musical features.";
                h.title=k->caption.isEmpty()?id:k->caption;
                for(int i=0;i<3;++i)if(k==tracks[i])h.title="Play "+Str::charToString('A'+mixFirst()+i);
                if(isSwitch(id))h.kind=k->lit?"Toggle  /  On":"Toggle  /  Off";
                else if(k->style==Key::tab)h.kind="View";
                else if(id=="Manage"||id=="Options")h.kind="Menu";
                if(!k->isEnabled())h.kind="Unavailable";
                return h;
            }
        }
        if(inside(soundtrack))return {"Session","Switch the active soundtrack, graph, learned preferences and Canon. Save MAGDA edits first. Use New session to start a separate score.","Choose",soundtrack.getText()};
        if(inside(session.title))return {"Session","Name the new soundtrack. Its rounds, approvals and mixes will be kept separate from the current score.","Type","Soundtrack name"};
        if(inside(session.source))return {"Session","Choose the donor for the learning switches below. Leave both off for a fresh start. Audio and approvals stay with their original score.","Choose","Learn from"};
        if(inside(roundPicker))return {"Session","Revisit a generation and load its takes for comparison or branching. Existing children and approvals are preserved.","Choose","Round"};
        if(inside(sourceTake))return {"Session","Choose the take to audition, edit or use as a parent. Check its letter before saving or approving a snapshot.","Choose","Active take"};
        if(inside(axis))return {"Next round","Choose the musical element to vary on the next branch. Listen to the new children before assigning any of them in Canon.","Choose","Focus"};
        if(inside(howMany))return {"Next round","Set the number of new children to render. The parent stays in its own node. Larger batches take longer.","Choose","Variations"};
        if(inside(direction))return {"Next round","Describe the style you want to explore, including genre, timbre and energy. This accompanies the next generation request and leaves existing audio intact.","Type","Style direction"};
        if(inside(depthB)||inside(depthC))return {"Next round","Set the first or last take depth. Higher values in Mid, High and builds rewrite more hook notes, add double kicks, fills and riff accents. Intermediate takes interpolate. One take uses Close. Wild goes to 200%: past 100% each take also gets 1 to 5 bold moves (octave leaps, mirrored or reversed bars, pushed downbeats, stutters, stop-time, a borrowed-key bar, bass octave pumps) and the pick favours the take that strays furthest.","Adjust",inside(depthB)?"Close variation":"Wild variation"};
        if(inside(tree.feedback))return {"Next round","Generate and Develop send these notes and musical context to MAGDA's Ascend Code model. Drafts stay here. Studio locks apply. If the model cannot produce a valid plan, the round stops. Clear notes to work offline.","Type","Feedback"};
        if(inside(soloPicker))return {"Preview","Isolate a layer for listening. Quick WAV can capture this isolation. Restore the full mix before sharing. Game stems remain separate.","Choose","Solo"};
        if(inside(heat)||inside(studioHeat)||inside(lab.fader))return {"Preview","Set listening intensity. Quick WAV can capture the current balance. Release audio uses Arrange settings and section gates. In Canon this value also targets a heat band.","Adjust","Playback heat"};
        if(inside(partPicker))return {"Preview","Jump to a bar of the Low take or audition an available score section. Pending sections need audio first. The arrangement stays in place.","Choose","Jump to"};
        if(inside(variation))return {"Session","Choose a saved version to preview, fork or manage. Approval makes it eligible for Canon. Assign it separately to a slot.","Choose","Library snapshot"};
        if(inside(variationName))return {"Session","Enter a name for the snapshot operation. Include a musical detail so you can find this version again.","Type","Snapshot name"};
        if(inside(lab.source))return {"Preview","Choose the source for the rehearsal. Use Canon to hear assigned phrases or a take to test an idea. Missing material limits available starts.","Choose","Rehearsal source"};
        if(inside(canon.section)||inside(canon.heatControl))return {"Canon","Target a section and heat band for audition or assignment. Selection alone leaves the pool intact. Check the layer before adding or removing a phrase.","Choose","Canon target"};
        if(inside(canon.member))return {"Canon","Choose an alternate in this slot for playback, promotion, weighting or removal. Selecting it leaves the primary unchanged.","Choose","Pool member"};
        if(inside(canon.weight))return {"Canon","Set relative odds, then apply the weight. Twice the weight gives twice the chance in the same weighted pool. The primary remains the default for Primary builds.","Adjust","Relative weight"};
        if(inside(studio.note)){
            if(studio.noteSlot)return {"ACE generation","Describe style, instruments and energy for a new performance or a new song. Left empty, the direction shown below the box is used.","Type","Direction"};
            return {"Session","Describe a listening issue at this point and add the note to keep it for review. Notes alone do not edit audio.","Type","Review note"};
        }
        if(inside(studio)){
            int i=studio.hit(pt-studio.getPosition());
            if(i>=0){
                auto v=studio.data["items"][i];
                return {v["scope"].toString(),v["help"].toString(),v["menu"].size()?"Choose":bool(v["switch"])?(bool(v["checked"])?"Toggle  /  On":"Toggle  /  Off"):"Action",v["label"].toString()};
            }
        }
        if(inside(lanes)){
            auto p=pt-lanes.getPosition();
            int i=lanes.top+(p.y-25)/37;
            if(p.y>=25 && p.y<247 && i<lanes.size()){
                if(lanes.roleAt(i,p))return {"Take","Choosing a role resets the heat range. Other fits any section, Transition leads into the next, and red means this section skips the role. Lock keeps the lane unchanged in future takes, 1 keeps it here only, and Unpinned clears either choice.","Menu","Lane role"};
                if(p.x>=857)return {"Preview","Isolate this instrument. Click again to restore the mix. A Quick WAV can include the solo. Release stems ignore this listening switch.","Toggle","Lane solo"};
                if(p.x>=512 && p.x<=739 && lanes.model["rows"][i]["id"].toString()!="slow")
                    return {"Preview","Drag either end to change the saved listening range for this take. Heat tests and Quick WAV use it. Game stems use the section gates instead.","Drag","Lane heat range"};
                return {"Preview","Scroll to see more waveforms and levels. Click a role chip to change the role or pin the lane. Use Edit in MAGDA to change sounds or automation. A pencil marks your edits.","Scroll","Instrument lanes"};
            }
        }
        if(inside(tree)){
            if(tree.renderingNode())return {"Next round","The dashed node follows the source of this render. A completed row shows its waveform. All takes become playable together when the batch succeeds.","Progress","Incoming takes"};
            auto a=pt-tree.getPosition();
            if(a.y<42 && a.x>=532 && a.x<=645)return {"View","Centre the current selection in the graph without changing the parent.","Action","Find current"};
            if(a.y<42 && a.x>=731)return {"View","Zoom into a branch or out for context. Fit frames the complete graph. You can also scroll over a node.","Action",a.x>=847?"Fit graph":a.x>=789?"Zoom in":"Zoom out"};
            if(a.y>=tree.mapTop && a.y<357)return {"Next round","The soundtrack template to scale, with the section you are building outlined. Bright blocks have approved takes. Click a section to set how many bars its new takes run. Without a choice a take keeps the length of its source.","Menu",tree.blockAt(a)>=0?"Template  /  "+tree.blocks[tree.blockAt(a)].name:Str("Template map")};
            if(a.y>=357 && a.y<=385 && a.x>790 && tree.refs.size())return {"Next round","Clear the additional references. The selected parent stays in the feedback strip.","Action","Clear pins"};
            auto p=(a.toFloat()-tree.origin)/tree.zoom;
            for(auto& n:tree.nodes){
                auto x=p.x-n.x;
                if(x<0||x>247||p.y<n.y+44||p.y>n.y+n.height()-8)continue;
                int row=juce::jlimit(0,n.count-1,int(p.y-n.y-44)/38);
                auto ref=n.id+":"+Str::charToString('A'+row);
                if(x>=128 && x<=160){
                    auto h=buttonHelp("Develop");h.title=n.saved?"Develop snapshot":"Develop "+ref;return h;
                }
                if(!n.saved && x>160 && x<199)return {"Next round","Pin or unpin this reference alongside the parent. Use up to four pins and explain what to borrow in Feedback.",tree.refs.contains(ref)?"Toggle  /  On":"Toggle  /  Off","Ref  /  "+ref};
                if(x>=199)return {"Session","Open actions for this specific source. Check the round and take in the menu before editing or approving. Delete round removes its audio for good and keeps its likes and dislikes.","Menu","Take actions"};
                if(n.saved)return {"Next round","Listen to this Library snapshot and select it as the source of a new fork. The original stays in the Library.","Select","Saved parent"};
                return {"Preview","Click to select and listen, click again to pause. Double-click for Mix. Right-click for actions. Selection also sets the next parent. A pencil on the waveform marks a take edited by hand in MAGDA.","Select","Take  /  "+ref};
            }
            return {"View","Drag the background to pan. Scroll to zoom. Click a take to select the parent and use Ref to pin additional ideas.","Navigate","Iteration graph"};
        }
        if(inside(lab)){
            auto p=pt-lab.getPosition();
            if(p.y>=327 && p.y<=394 && p.x>=12 && p.x<=894)return {"Preview","Choose a start section or queue the next transition during rehearsal. The arrangement and delivered files stay unchanged.","Select","Section"};
            return {"Preview","Follow the active section, next transition and layer gates while rehearsing. Use the heat fader to test the mix.","View","Heat Lab"};
        }
        if(inside(canon)){
            auto p=pt-canon.getPosition();
            if(p.y>=86 && p.y<=310){
                if(canon.phrases && p.x>=569 && p.x<894){
                    Str op=p.x<636?"Solo":p.x<714?"Mix":p.x<807?"Primary":"Remove";
                    auto h=buttonHelp(op);h.title=op;return h;
                }
                if(canon.phrases)return {"Canon","Select a layer or phrase. Scroll through alternatives and audition before promoting a primary or changing weights.","Select","Phrases"};
                return {"Canon","Select the layer and heat band. Double-click to inspect its alternate phrases. Empty slots need an approved source before playback.","Select","Assignment grid"};
            }
        }
        if(page==1 && pt.y>=207 && pt.y<=292 && pt.x>=22 && pt.x<=933)return {"Preview","Click the waveform to seek through the take. Playback position has no effect on release boundaries.","Seek","Take waveform"};
        return {};
    }
    Help hovered;
    juce::Point<int> helpPoint;
    juce::uint32 helpSince=0;
    void updateHelp(){
        auto pt=getMouseXYRelative();
        auto h=isMouseOver(true) && !juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown()?helpAt(pt):Help{};
        if(h.body!=hovered.body || h.title!=hovered.title || h.kind!=hovered.kind || pt.getDistanceFrom(helpPoint)>6){
            hovered=h;helpPoint=pt;helpSince=juce::Time::getMillisecondCounter();
        }
    }
    void paintOverChildren(juce::Graphics& g) override {
        if(dynamic_cast<juce::CallOutBox*>(juce::Component::getCurrentlyModalComponent()))return;
        bool show=hovered.body.isNotEmpty();
        if(!session.isVisible()){
            Help info=hovered;
            if(!show){
                if(page==0)info={"Next round","Like or Dislike trains future rounds. Approve adds to Canon."};
                if(page==1)info={"Preview","Heat and solos can print to Quick WAV. Game stems use section gates."};
                if(page==2)info={"Preview","Rehearse transitions here. The arrangement and game stems stay unchanged."};
                if(page==3)info={"Canon","Assignments feed the next build. Listening alone leaves the pool unchanged."};
                if(page==5)info={"Song","Picks are for listening. Place and x change which phrases a section owns in builds."};
                if(page==4)info={"Studio","Hover a control to check its effect on preview, master or game stems."};
            }
            auto ink=impactInk(info.scope);
            text(g,info.scope.toUpperCase(),31,636,119,21,12,ink,true);
            text(g,show?info.kind+"    /    "+info.title:info.body,154,636,314,21,13,C(0xffdae6f0));
        }
        if(!show || juce::Time::getMillisecondCounter()-helpSince<440)return;
        int x=juce::jlimit(9,getWidth()-459,helpPoint.x-60);
        int y=helpPoint.y+134<getHeight()?helpPoint.y+20:helpPoint.y-121;
        juce::Rectangle<int> box(x,y,450,110);
        auto ink=impactInk(hovered.scope);
        g.setColour(C(0x60000000));::magda::ruin::fillRoundedRectangle(g, box.translated(0,4).toFloat(),9);
        g.setColour(C(0xff111c29));::magda::ruin::fillRoundedRectangle(g, box.toFloat(),9);
        g.setColour(ink.withAlpha(.75f));g.drawRoundedRectangle(box.toFloat(),9,1);
        text(g,hovered.scope.toUpperCase(),x+14,y+6,120,24,12,ink,true);
        text(g,hovered.title,x+136,y+6,186,24,14,C(0xfff4f7fb),true);
        text(g,hovered.kind,x+322,y+6,114,24,13,ink,true,juce::Justification::centredRight);
        g.setFont(juce::Font(juce::FontOptions(14.f)));g.setColour(C(0xffdeebf5));
        ::magda::ruin::drawFittedText(g, hovered.body,box.reduced(14,7).withTrimmedTop(25),juce::Justification::centredLeft,4,.95f);
    }
