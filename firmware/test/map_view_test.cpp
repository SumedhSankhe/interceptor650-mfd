// Host tests for the Nav++ state decision (mfd/map_view.hpp): every state, the stale rules after a resume, and the wording.
#include "mfd/map_view.hpp"
#include <cassert>
#include <cstring>
#include <iostream>

using namespace mfd::mapnav;

namespace {
MapInputs linked() {
    MapInputs in;
    in.session_up = in.link_up = true;
    return in;
}

void check_link_states() {
    MapInputs in;
    assert(classify(in) == MapState::NoPhone);
    in.stations = 1;  // a phone joined the access point, no session yet
    assert(classify(in) == MapState::Connecting);
    in.session_up = true;  // session up but the phone stopped sending
    assert(classify(in) == MapState::LinkLost);
    in.stations = 0;
    assert(classify(in) == MapState::LinkLost);
    in.link_up = true;
    assert(classify(in) == MapState::NoRoute);
    // A session that ended (phone left) is no phone again, not "link lost".
    MapInputs gone;
    assert(classify(gone) == MapState::NoPhone);
}

void check_no_picture() {
    auto in = linked();
    assert(classify(in) == MapState::NoRoute);
    in.guidance_fresh = true;  // a fresh step and no picture: the arrow and the distance in text
    assert(classify(in) == MapState::TextArrow);
}

void check_live_and_stalled() {
    auto in = linked();
    in.frame_held = true;
    in.frame_since_resume = true;
    in.frame_age_ms = 250;
    assert(classify(in) == MapState::Live);
    in.frame_age_ms = live_max_age_ms;
    assert(classify(in) == MapState::Live);
    in.frame_age_ms = live_max_age_ms + 1;  // pictures stopped: held, marked
    assert(classify(in) == MapState::Stalled);
    in.frame_age_ms = hold_max_age_ms;
    assert(classify(in) == MapState::Stalled);
    in.frame_age_ms = hold_max_age_ms + 1;  // too old: not shown at all
    in.resumed_ago_ms = resume_grace_ms + 1;
    assert(classify(in) == MapState::NoRoute);
    in.guidance_fresh = true;
    assert(classify(in) == MapState::TextArrow);
}

void check_resume_never_shows_an_old_picture_as_live() {
    // Nav++ comes back on screen: the buffer holds a picture from minutes ago.
    auto in = linked();
    in.frame_held = true;
    in.frame_since_resume = false;
    in.frame_age_ms = 5 * 60 * 1000;
    in.resumed_ago_ms = 0;
    assert(classify(in) == MapState::Stalled);  // held, marked stale, until the next keyframe
    in.resumed_ago_ms = resume_grace_ms;
    assert(classify(in) == MapState::Stalled);
    in.resumed_ago_ms = resume_grace_ms + 1;  // no keyframe came: give up the old picture
    assert(classify(in) == MapState::NoRoute);
    // A picture decoded after the resume and young is live whatever came before.
    in.frame_since_resume = true;
    in.frame_age_ms = 100;
    assert(classify(in) == MapState::Live);
    // Even a young picture is not live when none was decoded since the resume (the decoder was off).
    in.frame_since_resume = false;
    in.frame_age_ms = 100;
    assert(classify(in) == MapState::Stalled);
}

void check_link_wins_over_picture() {
    auto in = linked();
    in.frame_held = in.frame_since_resume = true;
    in.frame_age_ms = 10;
    in.link_up = false;  // the phone is silent: the picture is not shown as current
    assert(classify(in) == MapState::LinkLost);
    in.session_up = false;
    in.stations = 1;
    assert(classify(in) == MapState::Connecting);
}

void check_wording() {
    const MapState all[] = {MapState::NoPhone, MapState::Connecting, MapState::LinkLost, MapState::Live,
                            MapState::Stalled, MapState::TextArrow,  MapState::NoRoute};
    for (auto s : all) {
        assert(std::strlen(name(s)) > 0 && name(s)[0] != '?');
        for (const char *t : {headline(s), subline(s)})
            for (const char *c = t; *c; ++c) assert(*c >= 0x20 && *c <= 0x7E);  // printable ASCII: the face's 32 and 22 px fonts
    }
    assert(std::strlen(headline(MapState::Live)) == 0);
    for (auto s : {MapState::NoPhone, MapState::Connecting, MapState::LinkLost, MapState::NoRoute})
        assert(std::strlen(headline(s)) > 0 && std::strlen(subline(s)) > 0);
    assert(shows_picture(MapState::Live) && shows_picture(MapState::Stalled) && !shows_picture(MapState::TextArrow) &&
           !shows_picture(MapState::NoRoute));
}
}  // namespace

int main() {
    check_link_states();
    check_no_picture();
    check_live_and_stalled();
    check_resume_never_shows_an_old_picture_as_live();
    check_link_wins_over_picture();
    check_wording();
    std::cout << "map_view tests passed\n";
}
