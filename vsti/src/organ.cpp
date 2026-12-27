#include "organ.h"
#include <cmath>
#include <cstring>

static constexpr double Turn = 6.283185307179586;
static constexpr int Bits = 11, Points = 1 << Bits, ZoneStep = 4, Zones = 34;   // a wave for every four semitones
// What a kind of pipe sounds like: how strong its partials are, in dB.
struct Tone {
    double roll;                           // less for every octave above the lowest
    double thin;                           // small pipes sound purer: how much
    double even = 0;                       // less for the even ones: the pipe is closed at one end
    struct { double hz = 1000, wide = 1, db = 0; } a = {}, b = {};   // what the body of it brings out, wherever the note is
    double roof = 20000, fall = 0;         // above this, so much less for every octave
    int n1 = 0; double d1 = 0;             // two partials that stand out
    int n2 = 0; double d2 = 0;
    enum { Open, Stopped, String, Reed } speaks = Open;
    float turns = 4, air = .5f;            // of the wave until it speaks; how much one hears of the wind
};
using T = Tone;
// Principals.
static constexpr Tone
    Principal{.roll = 6.5, .thin = 1, .n1 = 2, .d1 = 1.5}, Fugara{.roll = 4.4, .thin = .85, .n1 = 2, .d1 = 2.5, .n2 = 3, .d2 = 2.5, .speaks = T::String, .turns = 8, .air = .45f},
// Strings, the keen ones and the airy ones.
    Viola{.roll = 3.6, .thin = .75, .n1 = 2, .d1 = 4, .n2 = 3, .d2 = 3.5, .speaks = T::String, .turns = 10, .air = .45f},
    Gamba{.roll = 2.3, .thin = .6, .a = {2400, .9, 4}, .n1 = 2, .d1 = 3, .n2 = 3, .d2 = 5, .speaks = T::String, .turns = 11, .air = .5f},
    Cello{.roll = 4.1, .thin = .7, .a = {420, 1, 5}, .roof = 4200, .fall = 6, .n1 = 2, .d1 = 3, .speaks = T::String, .turns = 7, .air = .45f},
    Salicional{.roll = 4.8, .thin = .9, .n1 = 2, .d1 = 2.5, .n2 = 3, .d2 = 1.5, .speaks = T::String, .turns = 8, .air = .35f},
    Aeoline{.roll = 3.9, .thin = 1.05, .n1 = 2, .d1 = 1, .n2 = 4, .d2 = 2, .speaks = T::String, .turns = 9, .air = .7f},
    Dulciana{.roll = 7.4, .thin = 1.05, .n1 = 2, .d1 = 2, .turns = 6, .air = .3f},
    Angelica{.roll = 5.2, .thin = 1.1, .n1 = 3, .d1 = 2, .speaks = T::String, .turns = 9, .air = .6f},
// Flutes, open.
    OpenFlute{.roll = 13.5, .thin = 1.6, .turns = 5, .air = .8f}, Claribel{.roll = 15.5, .thin = 1.5, .n1 = 3, .d1 = 3, .turns = 5, .air = .7f},
    Hohlflute{.roll = 12, .thin = 1.4, .even = 5, .n1 = 3, .d1 = 4, .turns = 5, .air = 1}, Harmonic{.roll = 14.5, .thin = 1.1, .n1 = 2, .d1 = 4, .turns = 7, .air = .9f},
    Blockflute{.roll = 10.5, .thin = 1.5, .n1 = 2, .d1 = 2, .n2 = 3, .d2 = -3, .turns = 3, .air = 1.3f}, Suabe{.roll = 9.2, .thin = 1.5, .n1 = 2, .d1 = 1, .n2 = 4, .d2 = 3, .turns = 4, .air = .6f},
    Waldflute{.roll = 12.5, .thin = 1.7, .n1 = 2, .d1 = 3, .turns = 5, .air = .7f}, Nachthorn{.roll = 17, .thin = 1.4, .n1 = 3, .d1 = 5, .turns = 6, .air = 1.2f},
    Flageolet{.roll = 10, .thin = 1.7, .n1 = 2, .d1 = -2, .turns = 3, .air = 1}, Keraulophon{.roll = 6.5, .thin = 1, .a = {1900, .7, 7}, .n1 = 2, .d1 = -3, .turns = 6, .air = .9f},
// Between flute and string: they taper.
    Gemshorn{.roll = 7.6, .thin = 1.15, .n1 = 3, .d1 = 3, .n2 = 5, .d2 = 1.5, .turns = 5, .air = .5f}, Spitzflute{.roll = 8.8, .thin = 1.2, .n1 = 2, .d1 = -2, .n2 = 3, .d2 = 3, .turns = 5, .air = .6f},
// Flutes, stopped.
    Gedackt{.roll = 9.5, .thin = 1.3, .even = 25, .speaks = T::Stopped, .air = 1}, Bourdon{.roll = 11.5, .thin = 1.3, .even = 27, .speaks = T::Stopped, .turns = 4, .air = .8f},
    Chimney{.roll = 9.5, .thin = 1, .even = 22, .n1 = 5, .d1 = 9, .n2 = 6, .d2 = 16, .speaks = T::Stopped, .air = 1.1f}, Nason{.roll = 10.5, .thin = 1.2, .even = 24, .n1 = 3, .d1 = 7, .speaks = T::Stopped, .air = 1.2f},
    Quintadena{.roll = 8, .thin = 1, .even = 18, .n1 = 3, .d1 = 14, .n2 = 5, .d2 = 5, .speaks = T::Stopped, .turns = 6, .air = .8f}, Tibia{.roll = 17, .thin = 1.2, .even = 20, .speaks = T::Stopped, .turns = 5, .air = .35f},
    Subbass{.roll = 13, .thin = 1.5, .even = 25, .speaks = T::Stopped, .turns = 3.5f, .air = .5f},
// Reeds: trumpets and their like.
    Trumpet{.roll = 2.6, .thin = .32, .a = {1300, 1.1, 8}, .roof = 3600, .fall = 11, .speaks = T::Reed, .turns = 2, .air = .1f},
    Cornopean{.roll = 3.7, .thin = .36, .a = {1000, 1.1, 7}, .roof = 2700, .fall = 11, .speaks = T::Reed, .turns = 2.2f, .air = .1f},
    Chamade{.roll = 1.1, .thin = .22, .a = {2100, 1.1, 9}, .roof = 6000, .fall = 10, .speaks = T::Reed, .turns = 1.5f, .air = .1f},
    Militaire{.roll = .7, .thin = .25, .a = {2900, .8, 11}, .roof = 7000, .fall = 12, .n1 = 1, .d1 = -3, .speaks = T::Reed, .turns = 1.4f, .air = .1f},
    Bombarde{.roll = 1.6, .thin = .28, .a = {700, 1.2, 8}, .roof = 2600, .fall = 10, .speaks = T::Reed, .turns = 1.5f, .air = .1f},
    Trombone{.roll = 2.2, .thin = .3, .a = {480, 1.1, 7}, .roof = 1700, .fall = 10, .speaks = T::Reed, .turns = 1.5f, .air = .1f},
    Ophicleide{.roll = 1.2, .thin = .25, .a = {560, 1.3, 10}, .roof = 3000, .fall = 10, .speaks = T::Reed, .turns = 1.6f, .air = .12f},
    Sackbut{.roll = 3.4, .thin = .35, .a = {430, .9, 7}, .roof = 1500, .fall = 11, .speaks = T::Reed, .turns = 2, .air = .15f},
    Tuba{.roll = 5, .thin = .5, .a = {420, 1.2, 5}, .roof = 1500, .fall = 11, .speaks = T::Reed, .turns = 2.5f, .air = .1f},
    TubaDamore{.roll = 6.2, .thin = .6, .a = {520, .8, 5}, .roof = 1400, .fall = 10, .speaks = T::Reed, .turns = 3, .air = .2f},
    Diaphone{.roll = 4.6, .thin = .9, .a = {240, 1.1, 7}, .roof = 1200, .fall = 9, .speaks = T::Reed, .turns = 2.5f, .air = .2f},
// Reeds that play alone: a hump or two like a vowel.
    Oboe{.roll = 4.5, .thin = .4, .a = {1050, .55, 11}, .b = {2900, .45, 8}, .roof = 4200, .fall = 14, .speaks = T::Reed, .turns = 2.5f, .air = .1f},
    OrchestralOboe{.roll = 2.6, .thin = .3, .a = {1350, .4, 14}, .b = {3100, .35, 10}, .roof = 5000, .fall = 14, .n1 = 1, .d1 = -6, .speaks = T::Reed, .turns = 2.5f, .air = .12f},
    CorAnglais{.roll = 4, .thin = .4, .a = {930, .4, 14}, .b = {1950, .35, 6}, .roof = 3200, .fall = 13, .speaks = T::Reed, .turns = 3, .air = .12f},
    Fagotto{.roll = 4, .thin = .35, .a = {480, .55, 11}, .b = {1150, .45, 5}, .roof = 2600, .fall = 11, .speaks = T::Reed, .turns = 2, .air = .12f},
    Baryton{.roll = 4.6, .thin = .4, .a = {600, .5, 9}, .b = {1500, .5, 6}, .roof = 2800, .fall = 12, .speaks = T::Reed, .turns = 2.2f, .air = .15f},
    Clarinet{.roll = 4.4, .thin = .4, .even = 19, .a = {1500, .9, 4}, .roof = 3000, .fall = 11, .speaks = T::Reed, .turns = 3, .air = .15f},
    Krummhorn{.roll = 3.2, .thin = .4, .even = 13, .a = {1500, .8, 5}, .roof = 4000, .fall = 13, .speaks = T::Reed, .turns = 2, .air = .12f},
    Dulcian{.roll = 3.6, .thin = .4, .even = 6, .a = {1200, .6, 8}, .roof = 3400, .fall = 12, .speaks = T::Reed, .turns = 2, .air = .15f},
// And the short, buzzing ones.
    Regal{.roll = 1.6, .thin = .3, .a = {2300, .6, 11}, .b = {3900, .4, 6}, .roof = 5500, .fall = 14, .n1 = 1, .d1 = -11, .n2 = 2, .d2 = -5, .speaks = T::Reed, .turns = 1.5f, .air = .1f},
    Trichterregal{.roll = 2, .thin = .3, .a = {1500, .5, 11}, .b = {2900, .4, 7}, .roof = 4500, .fall = 14, .n1 = 1, .d1 = -9, .speaks = T::Reed, .turns = 1.5f, .air = .1f},
    Schalmei{.roll = 2.4, .thin = .3, .a = {1750, .6, 9}, .roof = 4500, .fall = 13, .n1 = 1, .d1 = -5, .speaks = T::Reed, .turns = 1.6f, .air = .1f},
    VoxHumana{.roll = 4, .thin = .3, .a = {720, .33, 15}, .b = {1180, .28, 12}, .roof = 2900, .fall = 15, .n1 = 1, .d1 = -4, .speaks = T::Reed, .turns = 2, .air = .3f};

const std::vector<Stop>& stops() {
    using S = Stop;
    static const std::vector<Stop> all = [] {
        std::vector<Stop> v = {
        {S::Great, S::Principals, "gtprincipal16", "Principal 16", "PRINCIPAL 16'", &Principal, {-12}, .95f},
        {S::Great, S::Principals, "principal8", "Principal 8", "PRINCIPAL 8'", &Principal, {0}, 1, true},
        {S::Great, S::Principals, "quint5", "Quint 5 1/3", "QUINT 5 1/3'", &Principal, {7}, .5f},
        {S::Great, S::Principals, "octave4", "Octave 4", "OCTAVE 4'", &Principal, {12}, .72f, true},
        {S::Great, S::Principals, "quint3", "Twelfth 2 2/3", "TWELFTH 2 2/3'", &Principal, {19}, .45f},
        {S::Great, S::Principals, "octave2", "Super Octave 2", "SUPER OCTAVE 2'", &Principal, {24}, .5f, true},
        {S::Great, S::Principals, "twentysecond", "Twenty-Second 1", "TWENTY-SECOND 1'", &Principal, {36}, .3f},
        {S::Great, S::Principals, "fugara8", "Fugara 8", "FUGARA 8'", &Fugara, {0}, .6f},
        {S::Great, S::Principals, "mixture", "Mixture IV", "MIXTURE IV", &Principal, {31, 36, 43, 48}, .27f, false, true},
        {S::Great, S::Principals, "scharf", "Scharf IV", "SCHARF IV", &Principal, {36, 43, 48, 55}, .22f, false, true},
        {S::Great, S::Flutes, "bourdon16", "Bourdon 16", "BOURDON 16'", &Bourdon, {-12}, .9f},
        {S::Great, S::Flutes, "bourdon8", "Bourdon 8", "BOURDON 8'", &Bourdon, {0}, .85f},
        {S::Great, S::Flutes, "flute8", "Open Flute 8", "OPEN FLUTE 8'", &OpenFlute, {0}, .9f},
        {S::Great, S::Flutes, "hohlflute8", "Hohlfloete 8", "HOHLFLÖTE 8'", &Hohlflute, {0}, .85f},
        {S::Great, S::Flutes, "flute4", "Chimney Flute 4", "CHIMNEY FL. 4'", &Chimney, {12}, .62f},
        {S::Great, S::Flutes, "waldflute8", "Waldfloete 8", "WALDFLÖTE 8'", &Waldflute, {0}, 0.8f},
        {S::Great, S::Flutes, "waldflute4", "Waldfloete 4", "WALDFLÖTE 4'", &Waldflute, {12}, 0.6f},
        {S::Great, S::Flutes, "waldflute2", "Waldfloete 2", "WALDFLÖTE 2'", &Waldflute, {24}, .4f},
        {S::Great, S::Flutes, "spitzflute2", "Spitzfloete 2", "SPITZFLÖTE 2'", &Spitzflute, {24}, .38f},
        {S::Great, S::Flutes, "cornet", "Cornet III", "CORNET III", &OpenFlute, {19, 24, 28}, .42f},
        {S::Great, S::Strings, "salicional16", "Salicional 16", "SALICIONAL 16'", &Salicional, {-12}, 0.42f},
        {S::Great, S::Strings, "gemshorn8", "Gemshorn 8", "GEMSHORN 8'", &Gemshorn, {0}, .6f},
        {S::Great, S::Strings, "salicional8", "Salicional 8", "SALICIONAL 8'", &Salicional, {0}, .42f},
        {S::Great, S::Strings, "gemshorn2", "Gemshorn 2", "GEMSHORN 2'", &Gemshorn, {24}, 0.36f},
        {S::Great, S::Reeds, "fagotto16", "Fagotto 16", "FAGOTTO 16'", &Fagotto, {-12}, .75f},
        {S::Great, S::Reeds, "trumpet16", "Trumpet 16", "TRUMPET 16'", &Trumpet, {-12}, .85f},
        {S::Great, S::Reeds, "trumpet8", "Trumpet 8", "TRUMPET 8'", &Trumpet, {0}, .95f},
        {S::Great, S::Reeds, "clarion4", "Clarion 4", "CLARION 4'", &Trumpet, {12}, .65f},

        {S::Swell, S::Principals, "fugara4", "Fugara 4", "FUGARA 4'", &Fugara, {12}, 0.45f},
        {S::Swell, S::Principals, "swgemshorn4", "Gemshorn 4", "GEMSHORN 4'", &Gemshorn, {12}, .5f},
        {S::Swell, S::Principals, "cymbal", "Cymbal III", "CYMBAL III", &Principal, {36, 43, 48}, .23f, false, true},
        {S::Swell, S::Flutes, "gedackt16", "Gedackt 16", "GEDACKT 16'", &Gedackt, {-12}, .8f},
        {S::Swell, S::Flutes, "gedackt8", "Gedackt 8", "GEDACKT 8'", &Gedackt, {0}, .85f},
        {S::Swell, S::Flutes, "chimney8", "Chimney Flute 8", "CHIMNEY FL. 8'", &Chimney, {0}, .8f},
        {S::Swell, S::Flutes, "suabe8", "Suabe Flute 8", "SUABE FLUTE 8'", &Suabe, {0}, 0.7f},
        {S::Swell, S::Flutes, "swflute4", "Flute 4", "FLUTE 4'", &OpenFlute, {12}, .6f},
        {S::Swell, S::Flutes, "nazard", "Nasard 2 2/3", "NASARD 2 2/3'", &Chimney, {19}, .45f},
        {S::Swell, S::Flutes, "piccolo2", "Piccolo 2", "PICCOLO 2'", &OpenFlute, {24}, .38f},
        {S::Swell, S::Flutes, "piccolo1", "Piccolo 1", "PICCOLO 1'", &OpenFlute, {36}, 0.26f},
        {S::Swell, S::Flutes, "tierce", "Tierce 1 3/5", "TIERCE 1 3/5'", &OpenFlute, {28}, .33f},
        {S::Swell, S::Flutes, "sesquialtera", "Sesquialtera II", "SESQUIALTERA II", &OpenFlute, {19, 28}, .42f},
        {S::Swell, S::Strings, "viola8", "Viola 8", "VIOLA 8'", &Viola, {0}, .55f},
        {S::Swell, S::Strings, "celeste8", "Voix Celeste II 8", "VOIX CÉLESTE II", &Viola, {0, 0}, .42f, false, false, 9},
        {S::Swell, S::Strings, "aeoline8", "Aeoline 8", "AEOLINE 8'", &Aeoline, {0}, .24f},
        {S::Swell, S::Strings, "aeolineceleste8", "Aeoline Celeste II 8", "AEOLINE CÉLESTE II", &Aeoline, {0, 0}, 0.2f, false, false, 7},
        {S::Swell, S::Strings, "salicet4", "Salicet 4", "SALICET 4'", &Salicional, {12}, .32f},
        {S::Swell, S::Reeds, "swfagotto16", "Bassoon 16", "BASSOON 16'", &Fagotto, {-12}, .55f},
        {S::Swell, S::Reeds, "swcoranglais16", "Cor Anglais 16", "COR ANGLAIS 16'", &CorAnglais, {-12}, .5f},
        {S::Swell, S::Reeds, "voxhumana16", "Vox Humana 16", "VOX HUMANA 16'", &VoxHumana, {-12}, 0.5f},
        {S::Swell, S::Reeds, "swfagotto8", "Bassoon 8", "BASSOON 8'", &Fagotto, {0}, 0.5f},
        {S::Swell, S::Reeds, "cornopean8", "Cornopean 8", "CORNOPEAN 8'", &Cornopean, {0}, .75f},
        {S::Swell, S::Reeds, "oboe8", "Oboe 8", "OBOE 8'", &Oboe, {0}, .6f},
        {S::Swell, S::Reeds, "voxhumana8", "Vox Humana 8", "VOX HUMANA 8'", &VoxHumana, {0}, .5f},
        {S::Swell, S::Reeds, "swclarion4", "Clarion 4", "CLARION 4'", &Cornopean, {12}, .5f},

        {S::Choir, S::Flutes, "quintadena16", "Quintadena 16", "QUINTADENA 16'", &Quintadena, {-12}, 0.65f},
        {S::Choir, S::Flutes, "quintadena8", "Quintadena 8", "QUINTADENA 8'", &Quintadena, {0}, .6f},
        {S::Choir, S::Flutes, "claribel8", "Claribel 8", "CLARIBEL 8'", &Claribel, {0}, .8f},
        {S::Choir, S::Flutes, "keraulophon8", "Keraulophon 8", "KERAULOPHON 8'", &Keraulophon, {0}, .55f},
        {S::Choir, S::Flutes, "nachthorn8", "Nachthorn 8", "NACHTHORN 8'", &Nachthorn, {0}, 0.8f},
        {S::Choir, S::Flutes, "quintadena4", "Quintadena 4", "QUINTADENA 4'", &Quintadena, {12}, 0.45f},
        {S::Choir, S::Flutes, "nachthorn4", "Nachthorn 4", "NACHTHORN 4'", &Nachthorn, {12}, .6f},
        {S::Choir, S::Flutes, "nason4", "Nason Flute 4", "NASON FLUTE 4'", &Nason, {12}, .55f},
        {S::Choir, S::Flutes, "suabe4", "Suabe Flute 4", "SUABE FLUTE 4'", &Suabe, {12}, .5f},
        {S::Choir, S::Flutes, "blockflute4", "Blockfloete 4", "BLOCKFLÖTE 4'", &Blockflute, {12}, .55f},
        {S::Choir, S::Flutes, "blockflute2", "Blockfloete 2", "BLOCKFLÖTE 2'", &Blockflute, {24}, .4f},
        {S::Choir, S::Flutes, "quarte2", "Quarte de Nasard 2", "QUARTE 2'", &Waldflute, {24}, .42f},
        {S::Choir, S::Flutes, "flageolet2", "Flageolet 2", "FLAGEOLET 2'", &Flageolet, {24}, .35f},
        {S::Choir, S::Flutes, "larigot", "Larigot 1 1/3", "LARIGOT 1 1/3'", &OpenFlute, {31}, .32f},
        {S::Choir, S::Flutes, "flageolet1", "Flageolet 1", "FLAGEOLET 1'", &Flageolet, {36}, 0.24f},
        {S::Choir, S::Flutes, "sifflute1", "Siffloete 1", "SIFFLÖTE 1'", &Flageolet, {36}, .26f},
        {S::Choir, S::Flutes, "speelfluyt1", "Speelfluyt 1", "SPEELFLUYT 1'", &Blockflute, {36}, .26f},
        {S::Choir, S::Flutes, "none", "None 8/9", "NONE 8/9'", &OpenFlute, {38}, .22f},
        {S::Choir, S::Strings, "dulciana8", "Dulciana 8", "DULCIANA 8'", &Dulciana, {0}, .3f},
        {S::Choir, S::Strings, "angelica8", "Vox Angelica 8", "VOX ANGELICA 8'", &Angelica, {0}, .28f, false, false, -6},
        {S::Choir, S::Strings, "undamaris8", "Unda Maris II 8", "UNDA MARIS II", &Claribel, {0, 0}, .4f, false, false, -8},
        {S::Choir, S::Strings, "spitzflute4", "Spitzfloete 4", "SPITZFLÖTE 4'", &Spitzflute, {12}, .5f},
        {S::Choir, S::Reeds, "regal16", "Regal 16", "REGAL 16'", &Regal, {-12}, 0.4f},
        {S::Choir, S::Reeds, "schalmei16", "Schalmei 16", "SCHALMEI 16'", &Schalmei, {-12}, 0.48f},
        {S::Choir, S::Reeds, "dulcian8", "Dulcian 8", "DULCIAN 8'", &Dulcian, {0}, .55f},
        {S::Choir, S::Reeds, "krummhorn8", "Krummhorn 8", "KRUMMHORN 8'", &Krummhorn, {0}, .62f},
        {S::Choir, S::Reeds, "regal8", "Regal 8", "REGAL 8'", &Regal, {0}, .4f},
        {S::Choir, S::Reeds, "trichterregal8", "Trichterregal 8", "TRICHTERREGAL 8'", &Trichterregal, {0}, .45f},
        {S::Choir, S::Reeds, "schalmei8", "Schalmei 8", "SCHALMEI 8'", &Schalmei, {0}, .48f},
        {S::Choir, S::Reeds, "schalmei4", "Schalmei 4", "SCHALMEI 4'", &Schalmei, {12}, .35f},

        {S::Solo, S::Flutes, "harmonic8", "Harmonic Flute 8", "HARMONIC FL. 8'", &Harmonic, {0}, 1.1f},
        {S::Solo, S::Flutes, "octaviante4", "Flute Octaviante 4", "FL. OCTAVIANTE 4'", &Harmonic, {12}, .8f},
        {S::Solo, S::Flutes, "octavin2", "Octavin 2", "OCTAVIN 2'", &Harmonic, {24}, .5f},
        {S::Solo, S::Flutes, "tibia16", "Tibia Clausa 16", "TIBIA CLAUSA 16'", &Tibia, {-12}, 1.1f},
        {S::Solo, S::Flutes, "tibia8", "Tibia Clausa 8", "TIBIA CLAUSA 8'", &Tibia, {0}, 1.2f},
        {S::Solo, S::Flutes, "cornet5", "Cornet V", "CORNET V", &OpenFlute, {0, 12, 19, 24, 28}, .55f},
        {S::Solo, S::Strings, "gamba8", "Gamba 8", "GAMBA 8'", &Gamba, {0}, .7f},
        {S::Solo, S::Strings, "cello8", "Cello 8", "CELLO 8'", &Cello, {0}, .8f},
        {S::Solo, S::Reeds, "clarinet8", "Clarinet 8", "CLARINET 8'", &Clarinet, {0}, .75f},
        {S::Solo, S::Reeds, "coranglais8", "Cor Anglais 8", "COR ANGLAIS 8'", &CorAnglais, {0}, .65f},
        {S::Solo, S::Reeds, "orchoboe8", "Orchestral Oboe 8", "ORCH. OBOE 8'", &OrchestralOboe, {0}, .55f},
        {S::Solo, S::Reeds, "baryton16", "Baryton 16", "BARYTON 16'", &Baryton, {-12}, .7f},
        {S::Solo, S::Reeds, "baryton8", "Baryton 8", "BARYTON 8'", &Baryton, {0}, 0.6f},
        {S::Solo, S::Reeds, "baryton4", "Baryton 4", "BARYTON 4'", &Baryton, {12}, 0.42f},
        {S::Solo, S::Reeds, "sobombarde16", "Bombarde 16", "BOMBARDE 16'", &Bombarde, {-12}, 1},
        {S::Solo, S::Reeds, "bombarde8", "Bombarde 8", "BOMBARDE 8'", &Bombarde, {0}, 0.95f},
        {S::Solo, S::Reeds, "soophicleide16", "Ophicleide 16", "OPHICLEIDE 16'", &Ophicleide, {-12}, 1.15f},
        {S::Solo, S::Reeds, "ophicleide8", "Ophicleide 8", "OPHICLEIDE 8'", &Ophicleide, {0}, 1.1f},
        {S::Solo, S::Reeds, "tuba16", "Tuba 16", "TUBA 16'", &Tuba, {-12}, 1.4f},
        {S::Solo, S::Reeds, "tuba8", "Tuba 8", "TUBA 8'", &Tuba, {0}, 1.45f},
        {S::Solo, S::Reeds, "tubadamore16", "Tuba d'Amore 16", "TUBA D'AMORE 16'", &TubaDamore, {-12}, 0.7f},
        {S::Solo, S::Reeds, "tubadamore8", "Tuba d'Amore 8", "TUBA D'AMORE 8'", &TubaDamore, {0}, .7f},
        {S::Solo, S::Reeds, "tubadamore4", "Tuba d'Amore 4", "TUBA D'AMORE 4'", &TubaDamore, {12}, 0.5f},
        {S::Solo, S::Reeds, "chamade8", "Trompette en Chamade 8", "EN CHAMADE 8'", &Chamade, {0}, 1.35f},
        {S::Solo, S::Reeds, "militaire8", "Trompette Militaire 8", "TR. MILITAIRE 8'", &Militaire, {0}, 1.2f},
        {S::Solo, S::Reeds, "diaphone8", "Diaphone 8", "DIAPHONE 8'", &Diaphone, {0}, 1.2f},
        {S::Solo, S::Reeds, "clarion2", "Clarion 2", "CLARION 2'", &Trumpet, {24}, 0.4f},

        {S::Pedal, S::Principals, "principal16", "Principal 16", "PRINCIPAL 16'", &Principal, {-12}, 1},
        {S::Pedal, S::Principals, "pedtwelfth10", "Twelfth 10 2/3", "TWELFTH 10 2/3'", &Principal, {-5}, 0.6f},
        {S::Pedal, S::Principals, "pedoctave8", "Octave 8", "OCTAVE 8'", &Principal, {0}, .85f},
        {S::Pedal, S::Principals, "pedtwelfth5", "Twelfth 5 1/3", "TWELFTH 5 1/3'", &Principal, {7}, 0.55f},
        {S::Pedal, S::Principals, "choral4", "Choralbass 4", "CHORALBASS 4'", &Principal, {12}, .6f},
        {S::Pedal, S::Principals, "pedtwentysecond2", "Twenty-Second 2", "TWENTY-SECOND 2'", &Principal, {24}, 0.42f},
        {S::Pedal, S::Principals, "pedmixture", "Mixture IV", "MIXTURE IV", &Principal, {19, 24, 31, 36}, .33f, false, true},
        {S::Pedal, S::Flutes, "gravissima64", "Gravissima 64", "GRAVISSIMA 64'", &Subbass, {-24, -17}, 1.15f},
        {S::Pedal, S::Flutes, "contra32", "Contra Bourdon 32", "CONTRA BOURDON 32'", &Subbass, {-24}, 1.25f},
        {S::Pedal, S::Flutes, "subbass16", "Subbass 16", "SUBBASS 16'", &Subbass, {-12}, 1.15f, true},
        {S::Pedal, S::Flutes, "quint10", "Quint 10 2/3", "QUINT 10 2/3'", &Bourdon, {-5}, .7f},
        {S::Pedal, S::Flutes, "pedgedackt8", "Gedackt 8", "GEDACKT 8'", &Gedackt, {0}, .8f},
        {S::Pedal, S::Flutes, "nachthorn2", "Nachthorn 2", "NACHTHORN 2'", &Nachthorn, {24}, .45f},
        {S::Pedal, S::Strings, "cello16", "Cello 16", "CELLO 16'", &Cello, {-12}, .8f},
        {S::Pedal, S::Strings, "pedcello8", "Cello 8", "CELLO 8'", &Cello, {0}, .65f},
        {S::Pedal, S::Reeds, "bombarde32", "Bombarde 32", "BOMBARDE 32'", &Bombarde, {-24}, 1.1f},
        {S::Pedal, S::Reeds, "ophicleide32", "Ophicleide 32", "OPHICLEIDE 32'", &Ophicleide, {-24}, 1.2f},
        {S::Pedal, S::Reeds, "trombone32", "Trombone 32", "TROMBONE 32'", &Trombone, {-24}, 1.1f},
        {S::Pedal, S::Reeds, "tuba32", "Tuba 32", "TUBA 32'", &Tuba, {-24}, 1.4f},
        {S::Pedal, S::Reeds, "ophicleide16", "Ophicleide 16", "OPHICLEIDE 16'", &Ophicleide, {-12}, 1.35f},
        {S::Pedal, S::Reeds, "bombarde16", "Bombarde 16", "BOMBARDE 16'", &Bombarde, {-12}, 1.15f},
        {S::Pedal, S::Reeds, "trombone16", "Trombone 16", "TROMBONE 16'", &Trombone, {-12}, 1.1f},
        {S::Pedal, S::Reeds, "pedtuba16", "Tuba 16", "TUBA 16'", &Tuba, {-12}, 1.35f},
        {S::Pedal, S::Reeds, "sackbut16", "Sackbut 16", "SACKBUT 16'", &Sackbut, {-12}, .9f},
        {S::Pedal, S::Reeds, "diaphone16", "Diaphone 16", "DIAPHONE 16'", &Diaphone, {-12}, 1.2f},
        {S::Pedal, S::Reeds, "pedtrumpet8", "Trumpet 8", "TRUMPET 8'", &Trumpet, {0}, .85f},
        {S::Pedal, S::Reeds, "pedclarion4", "Clarion 4", "CLARION 4'", &Trumpet, {12}, .6f}};
        static const char* where[] = {"Great ", "Swell ", "Choir ", "Solo ", "Pedal "};
        std::vector<const Tone*> tones;
        for (Stop& s : v) {
            s.shown = where[s.division] + s.shown;
            auto at = std::find(tones.begin(), tones.end(), s.tone);
            s.family = int(at - tones.begin());
            if (at == tones.end()) tones.push_back(s.tone);
        }
        return v;
    }();
    return all;
}

static uint32_t mix(uint32_t h) { h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; return h ^ h >> 16; }
static float chance(uint32_t h) { return float(mix(h) >> 8) * 0x1p-23f - 1; }   // -1..1
static float noise(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(int32_t(s)) * 0x1p-31f; }
static double hertz(double note) { return 440 * std::exp2((note - 69) / 12); }

// --- the waves

// How strong a partial is, in dB, at the pitch f.
static double partial(const Tone& t, int n, double f) {
    const double o = std::log2(n), at = n * f;
    double db = -t.roll * o - t.thin * .35 * std::pow(f / 100, .6) * (n - 1);
    if (n % 2 == 0) db -= t.even;
    for (const auto& h : {t.a, t.b}) if (h.db != 0) { const double d = std::log2(at / h.hz) / h.wide; db += h.db * std::exp(-d * d); }
    return db - t.fall * std::max(0., std::log2(at / t.roof)) + (n == t.n1 ? t.d1 : n == t.n2 ? t.d2 : 0);
}
// While it starts to speak: a pipe finds its octave or twelfth first, a reed is all rattle.
static double early(const Tone& t, int n) {
    switch (t.speaks) {
    case Tone::Open: return n == 1 ? -9 : n == 2 ? 5 : n < 6 ? 2 : -4;
    case Tone::Stopped: return n == 1 ? -7 : n == 3 ? 9 : n == 5 ? 5 : -3;
    case Tone::String: return n == 1 ? -12 : n < 5 ? 2 : 3;
    default: return n < 4 ? -4 : 2;
    }
}

struct Waves {
    std::vector<float> m;
    float* at(int family, int zone, int early) { return &m[size_t((family * Zones + zone) * 2 + early) * (Points + 1)]; }
    Waves() {
        std::vector<const Tone*> tones;
        for (const Stop& s : stops()) if (s.family == int(tones.size())) tones.push_back(s.tone);
        m.resize(tones.size() * Zones * 2 * (Points + 1));
        std::vector<float> sine(Points);
        for (int i = 0; i < Points; i++) sine[size_t(i)] = float(std::sin(Turn * i / Points));
        for (int k = 0; k < int(tones.size()); k++)
            for (int z = 0; z < Zones; z++) {
                const double f = hertz(z * ZoneStep + ZoneStep / 2.), top = hertz(z * ZoneStep + ZoneStep);
                const int most = std::clamp(int(19000 / top), 1, 72);
                for (int e = 0; e < 2; e++) {
                    float* w = at(k, z, e);
                    double power = 0;
                    for (int n = 1; n <= most; n++) {
                        const uint32_t h = uint32_t(k * 1000 + n);
                        const double db = partial(*tones[size_t(k)], n, f) + (e ? early(*tones[size_t(k)], n) : 0) + (n > 1 ? 1.5 * chance(h * 31 + uint32_t(z)) : 0);
                        if (db < -75) continue;
                        const float a = float(std::pow(10, db / 20));
                        power += a * a / 2;
                        const uint32_t from = mix(h + 5) >> (32 - Bits - 1) & (Points - 1);
                        for (int i = 0; i < Points; i++) w[i] += a * sine[(uint32_t(i * n) + (n > 1 ? from : 0)) & (Points - 1)];
                    }
                    const float even = float(1 / std::sqrt(power)) * (e ? .8f : 1);
                    for (int i = 0; i < Points; i++) w[i] *= even;
                    w[Points] = w[0];
                }
            }
    }
};
static Waves& waves() { static Waves w; return w; }
static int zoneOf(int note) { return std::clamp(note / ZoneStep, 0, Zones - 1); }

static int pitchOf(const Stop& s, size_t rank, int key) {
    int up = s.ranks[rank];
    if (s.mixture) {  // from octave to octave one step down the row of octaves and fifths
        static constexpr int row[] = {0, 7, 12, 19, 24, 31, 36, 43, 48, 55, 60};
        int k = int(std::find(row, row + 11, up) - row);
        k = std::max(int(rank) + 1, k - std::max(0, (key - 36) / 12));
        up = row[std::min(k, 10)];
    }
    int note = key + up;
    while (note > 128) note -= 12;
    while (note < 0) note += 12;
    return note;
}

// Ranks above the unison are tuned pure, so that they melt into it. And a stop of two equal ranks beats.
static double cents(const Stop& s, size_t rank, int key, int note) {
    static constexpr double pure[] = {0, 0, 3.91, 0, -13.69, 0, 0, 1.96, 0, 0, 0, 0};
    const bool pair = s.ranks.size() == 2 && s.ranks[0] == s.ranks[1];
    return pure[(note - key + 1200) % 12] + (pair && !rank ? 0 : s.cents);
}

// --- playing

float OrganSound::seconds(float v) { return .4f * std::pow(20.f, v); }

void OrganSound::start(double rate) {
    waves();
    rate_ = rate;
    for (Pipe& p : pipes_) p = {};
    down_ = {}; kept_ = {}; sounds_ = {}; next_ = 0;
    pedal_ = false;
    bend_ = 0; foot_ = 1; count_ = 1; noise_ = 77; tremble_ = 0;
    air_ = flow_ = 0; share_ = -1; box_ = 1; rings_ = 0; out_ = 0;
    std::memset(dull_, 0, sizeof dull_);
    std::memset(hiss_, 0, sizeof hiss_);
    room_.start(rate);
    for (int d = 0; d < 3; d++) busL_[d].assign(Chunk, 0), busR_[d].assign(Chunk, 0);
}

bool OrganSound::wants(const Stop& s, size_t i, int key) const {
    if (!down_[size_t(key)] && !kept_[size_t(key)]) return false;
    if (v_[Knobs + 2 * i] < .5f) return false;
    const int split = int(std::lround(v_[Split] * 60)) + 24;
    return s.division == Stop::Pedal ? key < split : key >= split || v_[Low] < .5f;
}

void OrganSound::check(int key) {
    for (size_t i = 0; i < stops().size(); i++) {
        const bool want = wants(stops()[i], i, key);
        bool& is = sounds_[i][size_t(key)];
        if (want == is) continue;
        is = want;
        if (want) speak(i, key);
        else for (Pipe& p : pipes_) if (p.held && p.stop == int(i) && p.key == key) p.held = false;
    }
}

void OrganSound::speak(size_t stop, int key) {
    const Stop& s = stops()[stop];
    const float speech = v_[Speech];
    for (size_t r = 0; r < s.ranks.size(); r++) {
        Pipe* p = nullptr;
        for (size_t k = 0; k < pipes_.size(); k++) {  // a silent one, or the faintest of those let go
            Pipe& q = pipes_[(next_ + k) % pipes_.size()];
            if (q.stop < 0) { p = &q; next_ = (next_ + k + 1) % pipes_.size(); break; }
            if (!q.held && (!p || q.e2 < p->e2)) p = &q;
        }
        if (!p) return;
        const int note = pitchOf(s, r, key);
        const double f = hertz(note + cents(s, r, key, note) / 100);
        const uint32_t who = mix(uint32_t(stop * 4096 + r * 256 + size_t(key)));
        const Tone& tone = *s.tone;
        static constexpr float spread[] = {1, .6f, -.7f, .35f, 1};
        *p = {};
        p->stop = int(stop); p->key = key; p->held = true;
        p->steady = waves().at(s.family, zoneOf(note), 0);
        p->onset = waves().at(s.family, zoneOf(note), 1);
        p->seed = mix(who ^ count_++ * 7919) | 1;
        p->at = mix(p->seed);
        p->step = f / rate_;
        p->own = chance(who * 3 + 1);
        // The pipes stand to the left and right in turn, the biggest at the sides.
        const float side = ((key & 1) ? 1.f : -1.f) * std::clamp(.75f - float(note - 24) / 130, .15f, .8f) * spread[s.division] + .08f * chance(who);
        const float loud = s.gain * .08f * std::exp2(float(60 - note) * (note < 60 ? .012f : .022f)) * (1 + .06f * chance(who * 5 + 2));
        p->left = loud * std::sqrt(1 - side * .8f);
        p->right = loud * std::sqrt(1 + side * .8f);
        p->apart = uint32_t(int64_t(std::llround(side * .0005 * f * 0x1p32)));
        // Some turns of its wave until it has found its tone.
        const float slow = .35f + 1.3f * speech;
        const float t = (.006f + tone.turns / float(f)) * slow;
        p->rise = 1 - std::exp(-2.2f / (t * float(rate_)));
        p->settle = 1 - std::exp(-1.1f / (t * float(rate_)));
        p->fall = 1 - std::exp(-2.f / ((.018f + 2.5f / float(f)) * float(rate_)));
        p->chiff = 1;
        p->puff = tone.air * speech * 1.1f;
        p->f = std::min(1.2f, 2 * std::sin(float(Turn) / 2 * std::min(.2f, float((tone.speaks == Tone::Stopped ? 3 : 2) * f / rate_))));
    }
}

void OrganSound::on(int key) {
    if (key < 0 || key > 127) return;
    kept_[size_t(key)] = false;
    if (down_[size_t(key)]++ == 0) {
        for (auto& s : sounds_) if (s[size_t(key)]) {  // the pedal still held it: say it again
            for (Pipe& p : pipes_) if (p.key == key) p.held = false;
            for (auto& t : sounds_) t[size_t(key)] = false;
            break;
        }
        check(key);
    }
}
void OrganSound::off(int key) {
    if (key < 0 || key > 127 || !down_[size_t(key)]) return;
    if (--down_[size_t(key)] == 0) kept_[size_t(key)] = pedal_, check(key);
}
void OrganSound::controller(int number, int value) {
    if (number == 11) foot_ = float(value) / 127;
    if (number == 64) {
        pedal_ = value >= 64;
        if (!pedal_) for (int k = 0; k < 128; k++) if (kept_[size_t(k)]) kept_[size_t(k)] = false, check(k);
    }
    if (number == 120 || number == 123) quiet();
}
void OrganSound::quiet() {
    down_ = {}; kept_ = {}; sounds_ = {};
    for (Pipe& p : pipes_) p.held = false;
}

void OrganSound::render(Pipe& p, float* l, float* r, int n, float pitch, float loud) {
    static constexpr float Part = 1.f / float(1u << (32 - Bits));
    static constexpr uint32_t Rest = (1u << (32 - Bits)) - 1;
    const uint32_t step = uint32_t(int64_t(p.step * double(pitch) * 0x1p32));
    const float to = p.held ? 1.f : 0.f, k = p.held ? p.rise : p.fall;
    const auto read = [](const float* w, uint32_t at) {
        const float* q = w + (at >> (32 - Bits));
        return q[0] + (q[1] - q[0]) * (float(at & Rest) * Part);
    };
    const float gl = p.left * loud, gr = p.right * loud;
    float e1 = p.e1, e2 = p.e2;
    uint32_t at = p.at;
    if (p.speaks < .995f) {
        float s = p.speaks;
        const float fade = 1 - p.settle * 1.5f;
        for (int i = 0; i < n; i++, at += step) {
            e1 += (to - e1) * k; e2 += (e1 - e2) * k;
            s += (1 - s) * p.settle;
            p.chiff *= fade;
            p.low += p.f * p.band;         // air rushing past the lip
            p.band += p.f * (noise(p.seed) - p.low - .5f * p.band);
            const float hiss = p.band * p.puff * p.chiff;
            const uint32_t b = at - p.apart;
            const float x = read(p.onset, at), y = read(p.onset, b);
            l[i] += gl * e2 * (x + (read(p.steady, at) - x) * s + hiss);
            r[i] += gr * e2 * (y + (read(p.steady, b) - y) * s + hiss);
        }
        p.speaks = s;
    } else
        for (int i = 0; i < n; i++, at += step) {
            e1 += (to - e1) * k; e2 += (e1 - e2) * k;
            l[i] += gl * e2 * read(p.steady, at);
            r[i] += gr * e2 * read(p.steady, at - p.apart);
        }
    p.at = at; p.e1 = e1; p.e2 = e2;
    if (!p.held && e2 < 2e-5f) p.stop = -1;
}

bool OrganSound::process(float* l, float* r, uint32_t frames) {
    // Stops can be pulled while keys are down.
    for (int k = 0; k < 128; k++) if (down_[size_t(k)] || kept_[size_t(k)]) check(k);
    float pulled = 0;
    for (size_t i = 0; i < stops().size(); i++)
        if (v_[Knobs + 2 * i] >= .5f) { const float g = stops()[i].gain * v_[Knobs + 2 * i + 1] / .7f; pulled += g * g * float(stops()[i].ranks.size()); }
    const float share = std::pow(1 + pulled, -.27f);   // a full organ is louder, but not ten times
    if (share_ < 0) share_ = share, box_ = v_[Box] * foot_;
    room_.set(std::round(v_[RoomSize] * 50) / 50, seconds(v_[RoomTime]));
    const float wet = v_[RoomMix], level = 4.8f * v_[Level] * v_[Level], shake = v_[Tremulant] >= .5f ? float(v_[TremDepth]) : 0;
    bool any = false;
    for (uint32_t done = 0; done < frames; done += Chunk) {
        const int n = int(std::min<uint32_t>(Chunk, frames - done));
        const float dt = float(n / rate_);
        float draws = 0;
        int live = 0;
        for (const Pipe& p : pipes_) if (p.stop >= 0) live++, draws += p.held ? p.left * p.left * 60 : 0;
        if (!live && rings_ <= 0) { share_ = share; air_ = flow_ = 0; continue; }
        any = true;
        // The bellows give way under many pipes, and swing back.
        const float pull = -std::sqrt(draws) * v_[Wind];
        flow_ += (300 * (pull - air_) - 14 * flow_) * dt;
        air_ += flow_ * dt;
        tremble_ += dt * (3 + 5 * v_[TremSpeed]);
        tremble_ -= std::floor(tremble_);
        const float wave = float(std::sin(Turn * tremble_)) * shake;
        const float mine = air_ * .004f, bend = std::exp2(bend_ / 12);
        share_ += (share - share_) * std::min(1.f, dt * 12);
        for (int d = 0; d < 3; d++) std::fill_n(busL_[d].begin(), n, 0.f), std::fill_n(busR_[d].begin(), n, 0.f);
        for (Pipe& p : pipes_) {
            if (p.stop < 0) continue;
            const Stop& s = stops()[size_t(p.stop)];
            const size_t d = s.division == Stop::Great ? 0 : s.division == Stop::Pedal ? 2 : 1;
            const float drift = v_[Drift];
            p.wander += noise(p.seed) * std::sqrt(dt) * 1.6f - p.wander * dt * 2;
            const float cents = drift * (p.own * 5 + p.wander * 2.2f) + (d != 2 ? wave * 14 : 0) + 7 * (1 - p.speaks) * v_[Speech];
            const float knob = v_[Knobs + 2 * size_t(p.stop) + 1];
            const float loud = knob * knob / .49f * share_ * (1 + air_ * .12f) * (1 + p.wander * .035f * drift) * (d != 2 ? 1 + wave * .22f : 1);
            render(p, busL_[d].data(), busR_[d].data(), n, bend * (1 + mine) * (1 + cents * 5.7779e-4f), loud);
        }
        // Leaking air, as long as something is played.
        const float leak = std::min(1.f, float(live) / 12) * v_[Wind] * .0035f;
        box_ += (v_[Box] * foot_ - box_) * std::min(1.f, dt * 25);
        const float shut = std::pow(10.f, (box_ - 1) * 1.1f), open = 1 - std::exp(-float(Turn) * (900 * std::pow(20.f, box_)) / float(rate_));
        float dryL[Chunk], dryR[Chunk], outL[Chunk]{}, outR[Chunk]{};
        for (int i = 0; i < n; i++) {
            const size_t k = size_t(i);
            dull_[0] += (busL_[1][k] - dull_[0]) * std::min(1.f, open);
            dull_[1] += (busR_[1][k] - dull_[1]) * std::min(1.f, open);
            hiss_[0] += (noise(noise_) - hiss_[0]) * .12f;
            hiss_[1] += (noise(noise_) - hiss_[1]) * .12f;
            dryL[i] = busL_[0][k] + busL_[2][k] + dull_[0] * shut + hiss_[0] * leak;
            dryR[i] = busR_[0][k] + busR_[2][k] + dull_[1] * shut + hiss_[1] * leak;
        }
        room_.run(dryL, dryR, outL, outR, n, wet * 1.1f);
        rings_ = live ? int(rate_ * seconds(v_[RoomTime]) * 1.6) : rings_ - n;
        const auto soft = [](float x) { const float a = std::abs(x); return a < .7f ? x : std::copysign(.7f + .3f * std::tanh((a - .7f) / .3f), x); };
        for (int i = 0; i < n; i++) {
            out_ += (level - out_) * .002f;
            l[done + uint32_t(i)] += soft((dryL[i] * (1 - .45f * wet) + outL[i]) * out_);
            r[done + uint32_t(i)] += soft((dryR[i] * (1 - .45f * wet) + outR[i]) * out_);
        }
    }
    return any;
}

std::vector<float> OrganSound::wave(const std::atomic<float>* v, int points) {
    std::vector<float> y(size_t(points), 0.f);
    static constexpr int Key = 48;
    int low = 999;
    for (size_t i = 0; i < stops().size(); i++) if (v[Knobs + 2 * i] >= .5f) for (size_t r = 0; r < stops()[i].ranks.size(); r++) low = std::min(low, pitchOf(stops()[i], r, Key));
    if (low == 999) return y;
    for (size_t i = 0; i < stops().size(); i++) {
        const Stop& s = stops()[i];
        if (v[Knobs + 2 * i] < .5f) continue;
        const float k = v[Knobs + 2 * i + 1];
        for (size_t r = 0; r < s.ranks.size(); r++) {
            const int note = pitchOf(s, r, Key);
            const float* w = waves().at(s.family, zoneOf(note), 0);
            const double turns = 2 * std::exp2((note - low) / 12.);
            for (int x = 0; x < points; x++) { const double at = turns * x / points; y[size_t(x)] += s.gain * k * k * w[int((at - std::floor(at)) * Points)]; }
        }
    }
    float most = 1e-6f;
    for (float a : y) most = std::max(most, std::abs(a));
    for (float& a : y) a /= most;
    return y;
}
