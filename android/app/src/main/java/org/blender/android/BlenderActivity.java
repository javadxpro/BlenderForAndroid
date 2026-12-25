package org.blender.android;

import org.libsdl.app.SDLActivity;

/**
 * Blender's Android entry activity.
 *
 * Everything else (native library loading, surface lifecycle, input, soft
 * keyboard) is inherited from SDL's {@code SDLActivity}; only Blender specific
 * behaviour belongs here. Later milestones override:
 *   - {@link #getArguments()} to forward a delegated argv (file to open, flags),
 *   - {@link #getMainSharedObject()} once the app links a real {@code libblender.so}
 *     instead of the M1 probe's {@code libmain.so}.
 */
public class BlenderActivity extends SDLActivity {
    private static final String TAG = "BlenderActivity";

    @Override
    protected String[] getArguments() {
        // M1: no arguments. The probe's SDL_main ignores them anyway.
        return new String[0];
    }
}
