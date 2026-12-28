#pragma once
struct DX11Device;
// BLOOM1 (native): the light sprites (sun, flares, lamps, brake lights) glow. While a frame is drawn a second target keeps only
// the additive draws; opaque ones clear it, see-through ones dim it, so nothing glows through a wall. When the frame is finished
// that target is halved down to 1/64, added up again with a soft filter, and laid over the picture (screen blend, so bright
// light never clips to a flat patch). settings.ini [display] bloom = strength (0 = off, 1 = normal), glow_sun = the sun's share.
bool Bloom_Init(DX11Device& dev);                 // after the states; false = off
bool Bloom_CreateTargets(DX11Device& dev);        // with the frame's targets
void Bloom_ReleaseTargets(DX11Device& dev);
void Bloom_Shutdown();
void Bloom_BindTargets(DX11Device& dev);          // the frame's targets, with or without the glow one
void Bloom_Clear(DX11Device& dev);
void Bloom_Compose(DX11Device& dev, bool race);   // onto the resolved back buffer
