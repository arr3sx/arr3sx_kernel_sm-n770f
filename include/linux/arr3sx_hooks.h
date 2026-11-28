#ifndef _LINUX_ARR3SX_HOOKS_H
#define _LINUX_ARR3SX_HOOKS_H

#include <linux/types.h>

#ifdef CONFIG_SOC_EXYNOS9810
void thermal_set_performance_bypass(bool enable);
void thermal_set_critical_bypass(bool enable);
bool thermal_critical_bypassed(void);
void exynos_hpgov_set_oc_mode(bool oc_enable);
#else
static inline void thermal_set_performance_bypass(bool enable) { }
static inline void thermal_set_critical_bypass(bool enable) { }
static inline bool thermal_critical_bypassed(void) { return false; }
static inline void exynos_hpgov_set_oc_mode(bool oc_enable) { }
#endif

#if defined(CONFIG_SOC_EXYNOS9810) && defined(CONFIG_ARM_EXYNOS_ACME)
void s2mps18_set_cpu_ocp_guard(bool enable);
bool s2mps18_get_cpu_ocp_guard(void);
unsigned int s2mps18_get_cpu_ocp_limit(void);
unsigned int s2mps18_get_cpu_ocp_events(void);
#else
static inline void s2mps18_set_cpu_ocp_guard(bool enable) { }
static inline bool s2mps18_get_cpu_ocp_guard(void) { return false; }
static inline unsigned int s2mps18_get_cpu_ocp_limit(void) { return 0; }
static inline unsigned int s2mps18_get_cpu_ocp_events(void) { return 0; }
#endif

#endif /* _LINUX_ARR3SX_HOOKS_H */
