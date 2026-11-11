#include <cm0/hardware.h>
#include <alsa/asoundlib.h>

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct TestElement {
    std::string name;
    long minimum = 0;
    long maximum = 100;
    long value = 50;
    bool decibels = false;
    bool playback = true;
    bool has_switch = true;
    bool enabled = true;
    bool fail_write = false;
    TestElement *next = nullptr;
};

struct TestCard {
    const char *name;
    std::vector<TestElement> elements;
};

struct TestMixer {
    int card = -1;
};

static std::vector<TestCard> cards;
static unsigned int live_mixers = 0;

int snd_mixer_open(snd_mixer_t **mixer, int) {
    *mixer = new TestMixer;
    ++live_mixers;
    return 0;
}
int snd_mixer_close(snd_mixer_t *mixer) {
    delete mixer;
    --live_mixers;
    return 0;
}
int snd_mixer_attach(snd_mixer_t *mixer, const char *name) {
    const std::string card(name);
    if (card == "default") mixer->card = 0;
    else if (card.rfind("hw:", 0) == 0) mixer->card = std::atoi(name + 3);
    return mixer->card >= 0 && static_cast<size_t>(mixer->card) < cards.size() ? 0 : -1;
}
int snd_mixer_selem_register(snd_mixer_t *, void *, void *) { return 0; }
int snd_mixer_load(snd_mixer_t *) { return 0; }
snd_mixer_elem_t *snd_mixer_first_elem(snd_mixer_t *mixer) {
    auto &elements = cards.at(mixer->card).elements;
    for (size_t i = 0; i < elements.size(); ++i)
        elements[i].next = i + 1 < elements.size() ? &elements[i + 1] : nullptr;
    return elements.empty() ? nullptr : &elements.front();
}
snd_mixer_elem_t *snd_mixer_elem_next(snd_mixer_elem_t *element) { return element->next; }
int snd_mixer_selem_is_active(snd_mixer_elem_t *) { return 1; }
unsigned int snd_mixer_selem_get_index(snd_mixer_elem_t *) { return 0; }
const char *snd_mixer_selem_get_name(snd_mixer_elem_t *element) { return element->name.c_str(); }
int snd_mixer_selem_has_playback_volume(snd_mixer_elem_t *element) { return element->playback; }
int snd_mixer_selem_has_playback_switch(snd_mixer_elem_t *element) { return element->has_switch; }
int snd_mixer_selem_has_playback_channel(snd_mixer_elem_t *, snd_mixer_selem_channel_id_t channel) {
    return channel == SND_MIXER_SCHN_FRONT_LEFT;
}
int snd_mixer_selem_get_playback_dB_range(snd_mixer_elem_t *element, long *low, long *high) {
    if (!element->decibels) return -1;
    *low = element->minimum;
    *high = element->maximum;
    return 0;
}
int snd_mixer_selem_get_playback_volume_range(snd_mixer_elem_t *element, long *low, long *high) {
    *low = element->minimum;
    *high = element->maximum;
    return 0;
}
int snd_mixer_selem_get_playback_dB(snd_mixer_elem_t *element, snd_mixer_selem_channel_id_t, long *value) {
    *value = element->value;
    return 0;
}
int snd_mixer_selem_get_playback_volume(snd_mixer_elem_t *element, snd_mixer_selem_channel_id_t, long *value) {
    *value = element->value;
    return 0;
}
int snd_mixer_selem_get_playback_switch(snd_mixer_elem_t *element, snd_mixer_selem_channel_id_t, int *enabled) {
    *enabled = element->enabled;
    return 0;
}
int snd_mixer_selem_set_playback_dB_all(snd_mixer_elem_t *element, long value, int) {
    if (element->fail_write) return -1;
    element->value = value;
    return 0;
}
int snd_mixer_selem_set_playback_volume_all(snd_mixer_elem_t *element, long value) {
    return snd_mixer_selem_set_playback_dB_all(element, value, 0);
}
int snd_mixer_selem_set_playback_switch_all(snd_mixer_elem_t *element, int enabled) {
    if (element->fail_write) return -1;
    element->enabled = enabled;
    return 0;
}
int snd_card_next(int *card) {
    ++*card;
    if (static_cast<size_t>(*card) >= cards.size()) *card = -1;
    return 0;
}
int snd_card_get_name(int card, char **name) {
    *name = strdup(cards.at(card).name);
    return 0;
}

int main() {
    using namespace lilygo::ui;
    cards = {
        {"HDMI", {{"Master", 0, 100, 88}}},
        {"ES8389", {{"Capture", 0, 100, 17, false, false},
                    {"DACL", -6000, 1200, -3000, true},
                    {"DACR", -6000, 1200, -3000, true}}},
    };
    Hardware hardware;
    VolumeState state;
    assert(hardware.read_volume(&state) == HardwareError::ok);
    // The onboard codec wins over HDMI even without a Master control.
    assert(state.percent == 24 && !state.muted);
    assert(hardware.set_volume(100) == HardwareError::ok);
    assert(cards[0].elements[0].value == 88);
    assert(cards[1].elements[0].value == 17); // Capture gain is untouched.
    assert(cards[1].elements[1].value == 0); // Never amplify above 0 dB.
    assert(cards[1].elements[2].value == 0);
    assert(hardware.set_volume(50) == HardwareError::ok);
    assert(cards[1].elements[1].value < -1500 && cards[1].elements[1].value > -1600);
    assert(cards[1].elements[1].value == cards[1].elements[2].value);
    assert(hardware.read_volume(&state) == HardwareError::ok && state.percent == 50);
    assert(hardware.set_volume(0) == HardwareError::ok);
    assert(hardware.read_volume(&state) == HardwareError::ok && state.muted && state.percent == 0);
    assert(hardware.set_volume(45) == HardwareError::ok);
    assert(hardware.read_volume(&state) == HardwareError::ok && !state.muted && state.percent == 45);
    assert(hardware.set_muted(true) == HardwareError::ok);
    assert(hardware.read_volume(&state) == HardwareError::ok && state.muted);
    assert(hardware.set_muted(false) == HardwareError::ok);
    assert(hardware.read_volume(&state) == HardwareError::ok && !state.muted && state.percent == 45);

    cards[1].elements[2].has_switch = false;
    assert(hardware.set_muted(true) == HardwareError::unsupported);
    assert(cards[1].elements[1].enabled); // No partial mute when a switch is absent.
    cards[1].elements[1].fail_write = true;
    assert(hardware.set_volume(30) == HardwareError::io_error);
    assert(hardware.set_volume(101) == HardwareError::invalid_argument);

    HardwarePaths paths;
    paths.alsa_card = "hw:0";
    Hardware hdmi(paths);
    assert(hdmi.set_volume(31) == HardwareError::ok);
    assert(cards[0].elements[0].value == 31);
    cards[0].elements.push_back({"Speaker", 0, 255, 127});
    paths.alsa_control = "Speaker";
    Hardware speaker(paths);
    assert(speaker.set_volume(100) == HardwareError::ok);
    assert(cards[0].elements[1].value == 255);
    assert(cards[0].elements[0].value == 31);

    cards = {{"codec", {{"DAC Playback Volume", 0, 200, 80}}}};
    assert(hardware.read_volume(&state) == HardwareError::ok && state.percent == 40);
    cards = {{"capture-only", {{"Capture", 0, 100, 70, false, false}}}};
    assert(hardware.read_volume(&state) == HardwareError::unavailable);
    assert(hardware.set_volume(30) == HardwareError::unavailable);
    cards.clear();
    assert(hardware.read_volume(&state) == HardwareError::unavailable);
    assert(live_mixers == 0);
}
