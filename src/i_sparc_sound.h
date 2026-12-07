//
// SPARC port: lean sound effect mixer.
//
// SDL_mixer's channel mixing copies every playing sound to a scratch
// buffer, runs a panning effect over it and then mixes it with volume
// scaling: three passes per sound, which cost about 6% of a 75MHz
// SuperSPARC.  Our sounds are already expanded to 16-bit stereo at the
// output rate, so instead they are mixed here in one pass, from a
// post-mix hook that runs in the audio thread after the music has been
// rendered.
//
// Nothing here depends on the machine: it is used wherever the mixer
// runs in native 16-bit stereo.  Where it doesn't, every function below
// does nothing and returns false, and i_sdlsound.c carries on as the
// original did.
//
// Included by i_sdlsound.c only, after NUM_CHANNELS is defined.
//

#ifndef I_SPARC_SOUND_H
#define I_SPARC_SOUND_H

#define SPARC_MIX_MAX_FRAMES 4096

typedef struct
{
    const Sint16 *data;     // interleaved stereo; NULL if not playing
    int frames;             // length in sample frames
    int pos;                // next frame to play
    int vl, vr;             // 0..256
} sparc_mix_channel_t;

static struct
{
    boolean on;
    sparc_mix_channel_t channels[NUM_CHANNELS];
    int buf[SPARC_MIX_MAX_FRAMES * 2];
} sparcmix;

// Runs in the audio thread: add the playing sounds to what SDL_mixer
// has put in the output buffer.

static void SPARC_MixPostMix(void *udata, Uint8 *stream, int len)
{
    Sint16 *out = (Sint16 *) stream;
    int frames = len / 4;
    boolean any = false;
    int c, i;

    if (frames > SPARC_MIX_MAX_FRAMES)
    {
        frames = SPARC_MIX_MAX_FRAMES;
    }

    for (c = 0; sparcmix.on && c < NUM_CHANNELS; ++c)
    {
        sparc_mix_channel_t *ch = &sparcmix.channels[c];
        const Sint16 *src;
        int *mb = sparcmix.buf;
        int n, vl, vr;

        if (ch->data == NULL)
        {
            continue;
        }

        if (!any)
        {
            memset(sparcmix.buf, 0, frames * 2 * sizeof(int));
            any = true;
        }

        n = ch->frames - ch->pos;

        if (n > frames)
        {
            n = frames;
        }

        src = ch->data + ch->pos * 2;
        vl = ch->vl;
        vr = ch->vr;

        // Both halves of each source frame hold the same sample.

        for (i = 0; i < n; ++i)
        {
            int s = src[i * 2];

            mb[0] += s * vl;
            mb[1] += s * vr;
            mb += 2;
        }

        ch->pos += n;

        if (ch->pos >= ch->frames)
        {
            ch->data = NULL;
        }
    }

    if (any)
    {
        for (i = 0; i < frames * 2; ++i)
        {
            int v = out[i] + (sparcmix.buf[i] >> 8);

            if (v > 32767)
            {
                v = 32767;
            }
            else if (v < -32768)
            {
                v = -32768;
            }

            out[i] = (Sint16) v;
        }
    }
}

// Call once the mixer is open.

static void I_SPARC_SoundInit(int freq, int format, int channels)
{
    sparcmix.on = format == AUDIO_S16SYS && channels == 2;

    Mix_SetPostMix(SPARC_MixPostMix, NULL);
}

// Converting a sound the first time it is played holds the game up
// for 6 ms on average and up to 18 on a 75MHz SuperSPARC, so do them
// all at the start.  name and cache are i_sdlsound.c's own functions.

static void I_SPARC_SoundPrecache(sfxinfo_t *sounds, int num_sounds,
                                  void (*name)(sfxinfo_t *, char *, size_t),
                                  boolean (*cache)(sfxinfo_t *))
{
    char namebuf[9];
    int i;

    if (!sparcmix.on)
    {
        return;
    }

    for (i = 0; i < num_sounds; ++i)
    {
        name(&sounds[i], namebuf, sizeof(namebuf));

        sounds[i].lumpnum = W_CheckNumForName(namebuf);

        if (sounds[i].lumpnum != -1)
        {
            cache(&sounds[i]);
        }
    }
}

// Each of these returns true if it dealt with the request, false if
// SDL_mixer's channels are in use and the caller should carry on.

// Left and right volume, 0..255.

static boolean I_SPARC_SoundVolume(int channel, int left, int right)
{
    if (!sparcmix.on)
    {
        return false;
    }

    sparcmix.channels[channel].vl = left + (left >> 7);
    sparcmix.channels[channel].vr = right + (right >> 7);

    return true;
}

// Play len bytes of 16-bit stereo.  The volume should already be set.

static boolean I_SPARC_SoundStart(int channel, const Uint8 *data, int len)
{
    if (!sparcmix.on)
    {
        return false;
    }

    SDL_LockAudio();
    sparcmix.channels[channel].frames = len / 4;
    sparcmix.channels[channel].pos = 0;
    sparcmix.channels[channel].data = (const Sint16 *) data;
    SDL_UnlockAudio();

    return true;
}

// After this returns the mixer no longer reads the sound's data.

static boolean I_SPARC_SoundStop(int channel)
{
    if (!sparcmix.on)
    {
        return false;
    }

    SDL_LockAudio();
    sparcmix.channels[channel].data = NULL;
    SDL_UnlockAudio();

    return true;
}

static boolean I_SPARC_SoundPlaying(int channel, boolean *playing)
{
    if (!sparcmix.on)
    {
        return false;
    }

    *playing = sparcmix.channels[channel].data != NULL;

    return true;
}

#endif /* #ifndef I_SPARC_SOUND_H */
