/*
 * arr3sx_kernel control sysfs interface (/sys/kernel/arr3sx/)
 *
 * Exposes unified kernel hooks for arr3sx_kernel_manager:
 *   - version        : kernel name and control ABI version
 *   - profile        : performance state (0=balanced, 1=performance, 2=extreme, 3=battery)
 *   - oc_enable      : CPUCL1 overclock enable (0=2704 MHz stock, 1=2860 MHz OC)
 *   - freq_lock_big  : lock big cluster (CPUCL1) to kHz, or 0 for dynamic scaling
 *   - freq_lock_lit  : lock little cluster (CPUCL0) to kHz, or 0 for dynamic scaling
 *   - thermal_bypass : bypass CPU/GPU thermal throttling (critical trips stay active)
 *   - ocp_guard      : toggle S2MPS18 BUCK2 dynamic OCP step-down guard
 *   - status         : single-read live telemetry and state summary
 */

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm_qos.h>
#include <linux/sysfs.h>
#include <linux/thermal.h>
#include <linux/arr3sx_hooks.h>
#include <soc/samsung/cal-if.h>

#define ARR3SX_KERNEL_NAME	"arr3sx_kernel"
#define ARR3SX_CONTROL_VERSION	"1.0"

#define CPUCL0_CAL_ID		0x0b040002
#define CPUCL1_CAL_ID		0x0b040003

#define BIG_MIN_KHZ		650000U
#define BIG_STOCK_MAX_KHZ	2704000U
#define BIG_OC_MAX_KHZ		2860000U
#define BIG_BATTERY_MAX_KHZ	1794000U

#define LIT_MIN_KHZ		455000U
#define LIT_MAX_KHZ		1794000U
#define LIT_BATTERY_MAX_KHZ	1456000U

enum arr3sx_profile {
	ARR3SX_PROFILE_BALANCED = 0,
	ARR3SX_PROFILE_PERFORMANCE = 1,
	ARR3SX_PROFILE_EXTREME = 2,
	ARR3SX_PROFILE_BATTERY = 3,
	ARR3SX_PROFILE_MAX
};

static DEFINE_MUTEX(arr3sx_lock);
static struct kobject *arr3sx_kobj;

static struct pm_qos_request arr3sx_big_min_qos;
static struct pm_qos_request arr3sx_big_max_qos;
static struct pm_qos_request arr3sx_lit_min_qos;
static struct pm_qos_request arr3sx_lit_max_qos;

enum arr3sx_thermal_mode {
	ARR3SX_THERMAL_STOCK = 0,
	ARR3SX_THERMAL_CUSTOM = 1,
	ARR3SX_THERMAL_OFF = 2,
	ARR3SX_THERMAL_MAX
};

static unsigned int cur_profile = ARR3SX_PROFILE_PERFORMANCE;
static bool cur_oc_enable = true;
static unsigned int cur_freq_lock_big;
static unsigned int cur_freq_lock_lit;
static unsigned int cur_thermal_mode = ARR3SX_THERMAL_STOCK;
static unsigned int cur_thermal_limit_c = 85;

static void arr3sx_apply_qos_locked(void)
{
	unsigned int big_cap;
	unsigned int lit_cap;

	if (cur_profile == ARR3SX_PROFILE_BATTERY) {
		big_cap = BIG_BATTERY_MAX_KHZ;
		lit_cap = LIT_BATTERY_MAX_KHZ;
	} else {
		big_cap = cur_oc_enable ? BIG_OC_MAX_KHZ : BIG_STOCK_MAX_KHZ;
		lit_cap = LIT_MAX_KHZ;
	}

	if (cur_freq_lock_big) {
		unsigned int target = clamp(cur_freq_lock_big, BIG_MIN_KHZ, big_cap);

		pm_qos_update_request(&arr3sx_big_min_qos, target);
		pm_qos_update_request(&arr3sx_big_max_qos, target);
	} else {
		pm_qos_update_request(&arr3sx_big_min_qos,
				      PM_QOS_CLUSTER1_FREQ_MIN_DEFAULT_VALUE);
		pm_qos_update_request(&arr3sx_big_max_qos, big_cap);
	}

	if (cur_freq_lock_lit) {
		unsigned int target = clamp(cur_freq_lock_lit, LIT_MIN_KHZ, lit_cap);

		pm_qos_update_request(&arr3sx_lit_min_qos, target);
		pm_qos_update_request(&arr3sx_lit_max_qos, target);
	} else {
		pm_qos_update_request(&arr3sx_lit_min_qos,
				      PM_QOS_CLUSTER0_FREQ_MIN_DEFAULT_VALUE);
		pm_qos_update_request(&arr3sx_lit_max_qos, lit_cap);
	}
}

static ssize_t version_show(struct kobject *kobj, struct kobj_attribute *attr,
			    char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%s %s\n",
			 ARR3SX_KERNEL_NAME, ARR3SX_CONTROL_VERSION);
}

static ssize_t oc_enable_show(struct kobject *kobj, struct kobj_attribute *attr,
			      char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", cur_oc_enable ? 1 : 0);
}

static ssize_t oc_enable_store(struct kobject *kobj, struct kobj_attribute *attr,
			       const char *buf, size_t count)
{
	bool val;
	int ret;

	ret = kstrtobool(buf, &val);
	if (ret)
		return ret;

	mutex_lock(&arr3sx_lock);
	cur_oc_enable = val;
	exynos_hpgov_set_oc_mode(val);
	arr3sx_apply_qos_locked();
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: oc_enable=%u\n", val ? 1 : 0);
	return count;
}

static ssize_t profile_show(struct kobject *kobj, struct kobj_attribute *attr,
			    char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", cur_profile);
}

static ssize_t profile_store(struct kobject *kobj, struct kobj_attribute *attr,
			     const char *buf, size_t count)
{
	unsigned int val;

	if (sysfs_streq(buf, "balanced"))
		val = ARR3SX_PROFILE_BALANCED;
	else if (sysfs_streq(buf, "performance"))
		val = ARR3SX_PROFILE_PERFORMANCE;
	else if (sysfs_streq(buf, "extreme"))
		val = ARR3SX_PROFILE_EXTREME;
	else if (sysfs_streq(buf, "battery"))
		val = ARR3SX_PROFILE_BATTERY;
	else if (kstrtouint(buf, 10, &val) || val >= ARR3SX_PROFILE_MAX)
		return -EINVAL;

	mutex_lock(&arr3sx_lock);
	cur_profile = val;
	switch (val) {
	case ARR3SX_PROFILE_BALANCED:
		cur_oc_enable = false;
		exynos_hpgov_set_oc_mode(false);
		thermal_set_performance_bypass(false);
		s2mps18_set_cpu_ocp_guard(true);
		break;
	case ARR3SX_PROFILE_PERFORMANCE:
		cur_oc_enable = true;
		exynos_hpgov_set_oc_mode(true);
		thermal_set_performance_bypass(false);
		s2mps18_set_cpu_ocp_guard(true);
		break;
	case ARR3SX_PROFILE_EXTREME:
		cur_oc_enable = true;
		exynos_hpgov_set_oc_mode(true);
		thermal_set_performance_bypass(true);
		s2mps18_set_cpu_ocp_guard(true);
		break;
	case ARR3SX_PROFILE_BATTERY:
		cur_oc_enable = false;
		exynos_hpgov_set_oc_mode(false);
		thermal_set_performance_bypass(false);
		s2mps18_set_cpu_ocp_guard(true);
		break;
	}
	arr3sx_apply_qos_locked();
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: profile=%u\n", val);
	return count;
}

static ssize_t freq_lock_big_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", cur_freq_lock_big);
}

static ssize_t freq_lock_big_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	unsigned int val;

	if (kstrtouint(buf, 10, &val))
		return -EINVAL;
	if (val != 0 && (val < BIG_MIN_KHZ || val > BIG_OC_MAX_KHZ))
		return -EINVAL;

	mutex_lock(&arr3sx_lock);
	cur_freq_lock_big = val;
	arr3sx_apply_qos_locked();
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: freq_lock_big=%u\n", val);
	return count;
}

static ssize_t freq_lock_lit_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", cur_freq_lock_lit);
}

static ssize_t freq_lock_lit_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	unsigned int val;

	if (kstrtouint(buf, 10, &val))
		return -EINVAL;
	if (val != 0 && (val < LIT_MIN_KHZ || val > LIT_MAX_KHZ))
		return -EINVAL;

	mutex_lock(&arr3sx_lock);
	cur_freq_lock_lit = val;
	arr3sx_apply_qos_locked();
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: freq_lock_lit=%u\n", val);
	return count;
}

static void arr3sx_apply_thermal_locked(void)
{
	switch (cur_thermal_mode) {
	case ARR3SX_THERMAL_STOCK:
	case ARR3SX_THERMAL_CUSTOM:
		thermal_set_performance_bypass(false);
		thermal_set_critical_bypass(false);
		break;
	case ARR3SX_THERMAL_OFF:
		thermal_set_performance_bypass(true);
		thermal_set_critical_bypass(true);
		break;
	}
}

static ssize_t thermal_mode_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", cur_thermal_mode);
}

static ssize_t thermal_mode_store(struct kobject *kobj,
				  struct kobj_attribute *attr,
				  const char *buf, size_t count)
{
	unsigned int val;

	if (kstrtouint(buf, 10, &val) || val >= ARR3SX_THERMAL_MAX)
		return -EINVAL;

	mutex_lock(&arr3sx_lock);
	cur_thermal_mode = val;
	arr3sx_apply_thermal_locked();
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: thermal_mode=%u\n", val);
	return count;
}

static ssize_t thermal_limit_c_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", cur_thermal_limit_c);
}

static ssize_t thermal_limit_c_store(struct kobject *kobj,
				     struct kobj_attribute *attr,
				     const char *buf, size_t count)
{
	unsigned int val;

	if (kstrtouint(buf, 10, &val) || val < 55 || val > 110)
		return -EINVAL;

	mutex_lock(&arr3sx_lock);
	cur_thermal_limit_c = val;
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: thermal_limit_c=%u\n", val);
	return count;
}

static ssize_t thermal_bypass_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n",
			 thermal_performance_bypassed() ? 1 : 0);
}

static ssize_t thermal_bypass_store(struct kobject *kobj,
				    struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	bool val;
	int ret;

	ret = kstrtobool(buf, &val);
	if (ret)
		return ret;

	mutex_lock(&arr3sx_lock);
	cur_thermal_mode = val ? ARR3SX_THERMAL_OFF : ARR3SX_THERMAL_STOCK;
	arr3sx_apply_thermal_locked();
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: thermal_bypass=%u (mode=%u)\n",
		val ? 1 : 0, cur_thermal_mode);
	return count;
}

static ssize_t ocp_guard_show(struct kobject *kobj,
			      struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n",
			 s2mps18_get_cpu_ocp_guard() ? 1 : 0);
}

static ssize_t ocp_guard_store(struct kobject *kobj,
			       struct kobj_attribute *attr,
			       const char *buf, size_t count)
{
	bool val;
	int ret;

	ret = kstrtobool(buf, &val);
	if (ret)
		return ret;

	mutex_lock(&arr3sx_lock);
	s2mps18_set_cpu_ocp_guard(val);
	mutex_unlock(&arr3sx_lock);

	pr_info("arr3sx_control: ocp_guard=%u\n", val ? 1 : 0);
	return count;
}

static ssize_t status_show(struct kobject *kobj, struct kobj_attribute *attr,
			   char *buf)
{
	unsigned long big_khz = cal_dfs_get_rate(CPUCL1_CAL_ID);
	unsigned long lit_khz = cal_dfs_get_rate(CPUCL0_CAL_ID);

	return scnprintf(buf, PAGE_SIZE,
			 "kernel=%s\n"
			 "version=%s\n"
			 "profile=%u\n"
			 "oc_enable=%u\n"
			 "freq_lock_big=%u\n"
			 "freq_lock_lit=%u\n"
			 "thermal_mode=%u\n"
			 "thermal_limit_c=%u\n"
			 "thermal_bypass=%u\n"
			 "critical_bypass=%u\n"
			 "ocp_guard=%u\n"
			 "ocp_limit=%u\n"
			 "ocp_events=%u\n"
			 "big_cur_khz=%lu\n"
			 "lit_cur_khz=%lu\n",
			 ARR3SX_KERNEL_NAME,
			 ARR3SX_CONTROL_VERSION,
			 cur_profile,
			 cur_oc_enable ? 1 : 0,
			 cur_freq_lock_big,
			 cur_freq_lock_lit,
			 cur_thermal_mode,
			 cur_thermal_limit_c,
			 thermal_performance_bypassed() ? 1 : 0,
			 thermal_critical_bypassed() ? 1 : 0,
			 s2mps18_get_cpu_ocp_guard() ? 1 : 0,
			 s2mps18_get_cpu_ocp_limit(),
			 s2mps18_get_cpu_ocp_events(),
			 big_khz,
			 lit_khz);
}

static struct kobj_attribute version_attr = __ATTR_RO(version);
static struct kobj_attribute oc_enable_attr = __ATTR_RW(oc_enable);
static struct kobj_attribute profile_attr = __ATTR_RW(profile);
static struct kobj_attribute freq_lock_big_attr = __ATTR_RW(freq_lock_big);
static struct kobj_attribute freq_lock_lit_attr = __ATTR_RW(freq_lock_lit);
static struct kobj_attribute thermal_mode_attr = __ATTR_RW(thermal_mode);
static struct kobj_attribute thermal_limit_c_attr = __ATTR_RW(thermal_limit_c);
static struct kobj_attribute thermal_bypass_attr = __ATTR_RW(thermal_bypass);
static struct kobj_attribute ocp_guard_attr = __ATTR_RW(ocp_guard);
static struct kobj_attribute status_attr = __ATTR_RO(status);

static struct attribute *arr3sx_attrs[] = {
	&version_attr.attr,
	&oc_enable_attr.attr,
	&profile_attr.attr,
	&freq_lock_big_attr.attr,
	&freq_lock_lit_attr.attr,
	&thermal_mode_attr.attr,
	&thermal_limit_c_attr.attr,
	&thermal_bypass_attr.attr,
	&ocp_guard_attr.attr,
	&status_attr.attr,
	NULL,
};

static struct attribute_group arr3sx_attr_group = {
	.attrs = arr3sx_attrs,
};

static int __init arr3sx_control_init(void)
{
	int ret;

	pm_qos_add_request(&arr3sx_big_min_qos, PM_QOS_CLUSTER1_FREQ_MIN,
			   PM_QOS_CLUSTER1_FREQ_MIN_DEFAULT_VALUE);
	pm_qos_add_request(&arr3sx_big_max_qos, PM_QOS_CLUSTER1_FREQ_MAX,
			   PM_QOS_CLUSTER1_FREQ_MAX_DEFAULT_VALUE);
	pm_qos_add_request(&arr3sx_lit_min_qos, PM_QOS_CLUSTER0_FREQ_MIN,
			   PM_QOS_CLUSTER0_FREQ_MIN_DEFAULT_VALUE);
	pm_qos_add_request(&arr3sx_lit_max_qos, PM_QOS_CLUSTER0_FREQ_MAX,
			   PM_QOS_CLUSTER0_FREQ_MAX_DEFAULT_VALUE);

	arr3sx_kobj = kobject_create_and_add("arr3sx", kernel_kobj);
	if (!arr3sx_kobj)
		return -ENOMEM;

	ret = sysfs_create_group(arr3sx_kobj, &arr3sx_attr_group);
	if (ret) {
		kobject_put(arr3sx_kobj);
		return ret;
	}

	pr_info("arr3sx_control: initialized /sys/kernel/arr3sx (%s %s)\n",
		ARR3SX_KERNEL_NAME, ARR3SX_CONTROL_VERSION);
	return 0;
}
late_initcall(arr3sx_control_init);

MODULE_DESCRIPTION("arr3sx_kernel sysfs control interface");
MODULE_LICENSE("GPL v2");
