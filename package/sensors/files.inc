// Single worker for reverse calls. TFTP writes share its VFS lock.
// Only publish counts and protocol identifiers, never calibration data.
static inline void socFsInc(unsigned i) {
    __atomic_add_fetch(&soc_sensor_fs[i],1u,__ATOMIC_RELAXED);
}
static inline void socWriteCount(int rc,uint32_t len) {
    socFsInc(rc ? 10u : (len ? 9u : 8u));
}
static inline void socReplyCount(int32_t res,uint32_t handle,uint32_t sc) {
    if (!res) return;
    socFsInc(12);
    soc_sensor_fs[13]=(uint32_t)res;
    soc_sensor_fs[14]=handle;
    soc_sensor_fs[15]=sc;
}
static inline void socRecordFs(const char *op,const char *s,uint32_t bytes,uint32_t call) {
    char path[256];
    sheng_sns_norm_path(s,path,sizeof(path));
    const char *leaf=sheng_sns_basename(path);
    if (!strcmp(op,"STD_OPENDIR_HIT")) {
        if (sheng_sns_is_registry_dir(path)) socFsInc(1);
        if (sheng_sns_is_config_dir(path)) socFsInc(bytes ? 3u : 2u);
    } else if (!strcmp(op,"STD_OPEN_HIT")) {
        const char *const names[]={"sns_cm","default_sensors.ambient_light","stk3bcx_0_platform.config",
            "tsl2522_0_platform.config","lsm6dso_0_platform.config","sns_reg_config"};
        for (unsigned i=0;i<6;i++) if (sheng_sns_eq_ci(leaf,names[i]))
            __atomic_fetch_or(&soc_sensor_boot[10],1u<<i,__ATOMIC_RELAXED);
        if (sheng_sns_eq_ci(leaf,"sns_reg_version")) socFsInc(4);
        else if (sheng_sns_starts_ci(path,"sys/devices/") ||
                 sheng_sns_eq_ci(path,"vendor/etc/sensors/sns_reg_config")) socFsInc(5);
        else {
            size_t n=sheng_sns_len(leaf);
            if (n>=5 && sheng_sns_eq_ci(leaf+n-5,".json")) socFsInc(6);
            else if (sheng_sns_starts_ci(path,"mnt/vendor/persist/sensors/registry/registry/") ||
                     sheng_sns_starts_ci(path,"persist/sensors/registry/registry/") ||
                     sheng_sns_starts_ci(path,"sensors/registry/registry/") ||
                     sheng_sns_starts_ci(path,"registry/")) socFsInc(7);
        }
    } else if (!strcmp(op,"STD_OPEN_MISS") && sheng_sns_eq_ci(leaf,"oemconfig.so")) {
        if (!soc_sensor_fs[11]) soc_sensor_fs[11]=call;
    }
}
