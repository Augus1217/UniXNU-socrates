// E16JE read-only call lifetime for the on-change proximity subscription.
extern "C" int soc_voice_lease(void);
extern "C" int soc_voice_lease(void) {
    return voiceGranted(__atomic_load_n(&voice.requestedCall,__ATOMIC_ACQUIRE)) ? 1 : 0;
}
