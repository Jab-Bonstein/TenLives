/* Model identifier -> the name Apple sells it under ("MacBookPro8,1" -> "MacBook Pro (13-inch, Early 2011)").
 * Where one identifier covers two releases, the processor number decides (cpu = CPUID brand string). */
static const struct { const char *id, *cpus, *name; } rt_mac_models[] = {	/* cpus: only when one of these numbers is in the brand string */
    {"MacBookPro8,1","2435M 2640M","MacBook Pro (13-inch, Late 2011)"}, {"MacBookPro8,1",0,"MacBook Pro (13-inch, Early 2011)"},
    {"MacBookPro8,2","2675QM 2760QM 2860QM","MacBook Pro (15-inch, Late 2011)"}, {"MacBookPro8,2",0,"MacBook Pro (15-inch, Early 2011)"},
    {"MacBookPro8,3","2760QM 2860QM","MacBook Pro (17-inch, Late 2011)"}, {"MacBookPro8,3",0,"MacBook Pro (17-inch, Early 2011)"},
    {"MacBookPro10,1","3635QM 3740QM 3840QM","MacBook Pro (Retina, 15-inch, Early 2013)"}, {"MacBookPro10,1",0,"MacBook Pro (Retina, 15-inch, Mid 2012)"},
    {"MacBookPro10,2","3230M 3337U 3540M","MacBook Pro (Retina, 13-inch, Early 2013)"}, {"MacBookPro10,2",0,"MacBook Pro (Retina, 13-inch, Late 2012)"},
    {"MacBookPro11,1","4278U 4308U 4578U","MacBook Pro (Retina, 13-inch, Mid 2014)"}, {"MacBookPro11,1",0,"MacBook Pro (Retina, 13-inch, Late 2013)"},
    {"MacBookPro11,2","4770HQ 4870HQ 4980HQ","MacBook Pro (Retina, 15-inch, Mid 2014)"}, {"MacBookPro11,2",0,"MacBook Pro (Retina, 15-inch, Late 2013)"},
    {"MacBookPro11,3","4870HQ 4980HQ","MacBook Pro (Retina, 15-inch, Mid 2014)"}, {"MacBookPro11,3",0,"MacBook Pro (Retina, 15-inch, Late 2013)"},
    {"MacBookAir6,1","4260U","MacBook Air (11-inch, Early 2014)"}, {"MacBookAir6,1",0,"MacBook Air (11-inch, Mid 2013)"},
    {"MacBookAir6,2","4260U","MacBook Air (13-inch, Early 2014)"}, {"MacBookAir6,2",0,"MacBook Air (13-inch, Mid 2013)"},
    {"MacBookAir7,2","5350U","MacBook Air (13-inch, 2017)"}, {"MacBookAir7,2",0,"MacBook Air (13-inch, Early 2015)"},
    {"MacBookPro1,1",0,"MacBook Pro (15-inch, Early 2006)"}, {"MacBookPro1,2",0,"MacBook Pro (17-inch, 2006)"}, {"MacBookPro2,1",0,"MacBook Pro (17-inch, Late 2006)"},
    {"MacBookPro2,2",0,"MacBook Pro (15-inch, Late 2006)"}, {"MacBookPro3,1",0,"MacBook Pro (2007)"}, {"MacBookPro4,1",0,"MacBook Pro (Early 2008)"},
    {"MacBookPro5,1",0,"MacBook Pro (15-inch, Late 2008)"}, {"MacBookPro5,2",0,"MacBook Pro (17-inch, 2009)"}, {"MacBookPro5,3",0,"MacBook Pro (15-inch, Mid 2009)"},
    {"MacBookPro5,4",0,"MacBook Pro (15-inch, Mid 2009)"}, {"MacBookPro5,5",0,"MacBook Pro (13-inch, Mid 2009)"}, {"MacBookPro6,1",0,"MacBook Pro (17-inch, Mid 2010)"},
    {"MacBookPro6,2",0,"MacBook Pro (15-inch, Mid 2010)"}, {"MacBookPro7,1",0,"MacBook Pro (13-inch, Mid 2010)"}, {"MacBookPro9,1",0,"MacBook Pro (15-inch, Mid 2012)"},
    {"MacBookPro9,2",0,"MacBook Pro (13-inch, Mid 2012)"}, {"MacBookPro11,4",0,"MacBook Pro (Retina, 15-inch, Mid 2015)"}, {"MacBookPro11,5",0,"MacBook Pro (Retina, 15-inch, Mid 2015)"},
    {"MacBookPro12,1",0,"MacBook Pro (Retina, 13-inch, Early 2015)"}, {"MacBookPro13,1",0,"MacBook Pro (13-inch, 2016)"}, {"MacBookPro13,2",0,"MacBook Pro (13-inch, 2016)"},
    {"MacBookPro13,3",0,"MacBook Pro (15-inch, 2016)"}, {"MacBookPro14,1",0,"MacBook Pro (13-inch, 2017)"}, {"MacBookPro14,2",0,"MacBook Pro (13-inch, 2017)"},
    {"MacBookPro14,3",0,"MacBook Pro (15-inch, 2017)"}, {"MacBookPro15,1",0,"MacBook Pro (15-inch, 2018)"}, {"MacBookPro15,2",0,"MacBook Pro (13-inch, 2018)"},
    {"MacBookPro15,3",0,"MacBook Pro (15-inch, 2018)"}, {"MacBookPro15,4",0,"MacBook Pro (13-inch, 2019)"}, {"MacBookPro16,1",0,"MacBook Pro (16-inch, 2019)"},
    {"MacBookPro16,2",0,"MacBook Pro (13-inch, 2020)"}, {"MacBookPro16,3",0,"MacBook Pro (13-inch, 2020)"}, {"MacBookPro16,4",0,"MacBook Pro (16-inch, 2019)"},
    {"MacBook1,1",0,"MacBook (13-inch, Mid 2006)"}, {"MacBook2,1",0,"MacBook (13-inch, Late 2006)"}, {"MacBook3,1",0,"MacBook (13-inch, Late 2007)"}, {"MacBook4,1",0,"MacBook (13-inch, 2008)"},
    {"MacBook5,1",0,"MacBook (13-inch, Aluminum, Late 2008)"}, {"MacBook5,2",0,"MacBook (13-inch, 2009)"}, {"MacBook6,1",0,"MacBook (13-inch, Late 2009)"}, {"MacBook7,1",0,"MacBook (13-inch, Mid 2010)"},
    {"MacBook8,1",0,"MacBook (Retina, 12-inch, Early 2015)"}, {"MacBook9,1",0,"MacBook (Retina, 12-inch, Early 2016)"}, {"MacBook10,1",0,"MacBook (Retina, 12-inch, 2017)"},
    {"MacBookAir1,1",0,"MacBook Air (Early 2008)"}, {"MacBookAir2,1",0,"MacBook Air (Late 2008)"}, {"MacBookAir3,1",0,"MacBook Air (11-inch, Late 2010)"}, {"MacBookAir3,2",0,"MacBook Air (13-inch, Late 2010)"},
    {"MacBookAir4,1",0,"MacBook Air (11-inch, Mid 2011)"}, {"MacBookAir4,2",0,"MacBook Air (13-inch, Mid 2011)"}, {"MacBookAir5,1",0,"MacBook Air (11-inch, Mid 2012)"}, {"MacBookAir5,2",0,"MacBook Air (13-inch, Mid 2012)"},
    {"MacBookAir7,1",0,"MacBook Air (11-inch, Early 2015)"}, {"MacBookAir8,1",0,"MacBook Air (Retina, 13-inch, 2018)"}, {"MacBookAir8,2",0,"MacBook Air (Retina, 13-inch, 2019)"}, {"MacBookAir9,1",0,"MacBook Air (Retina, 13-inch, 2020)"},
    {"iMac4,1",0,"iMac (Early 2006)"}, {"iMac4,2",0,"iMac (17-inch, Mid 2006)"}, {"iMac5,1",0,"iMac (Late 2006)"}, {"iMac5,2",0,"iMac (17-inch, Late 2006)"}, {"iMac6,1",0,"iMac (24-inch, Late 2006)"},
    {"iMac7,1",0,"iMac (Mid 2007)"}, {"iMac8,1",0,"iMac (Early 2008)"}, {"iMac9,1",0,"iMac (Early 2009)"}, {"iMac10,1",0,"iMac (Late 2009)"}, {"iMac11,1",0,"iMac (27-inch, Late 2009)"},
    {"iMac11,2",0,"iMac (21.5-inch, Mid 2010)"}, {"iMac11,3",0,"iMac (27-inch, Mid 2010)"}, {"iMac12,1",0,"iMac (21.5-inch, 2011)"}, {"iMac12,2",0,"iMac (27-inch, Mid 2011)"},
    {"iMac13,1",0,"iMac (21.5-inch, Late 2012)"}, {"iMac13,2",0,"iMac (27-inch, Late 2012)"}, {"iMac14,1",0,"iMac (21.5-inch, Late 2013)"}, {"iMac14,2",0,"iMac (27-inch, Late 2013)"},
    {"iMac14,3",0,"iMac (21.5-inch, Late 2013)"}, {"iMac14,4",0,"iMac (21.5-inch, Mid 2014)"}, {"iMac15,1",0,"iMac (Retina 5K, 27-inch, Late 2014)"}, {"iMac16,1",0,"iMac (21.5-inch, Late 2015)"},
    {"iMac16,2",0,"iMac (21.5-inch, Late 2015)"}, {"iMac17,1",0,"iMac (Retina 5K, 27-inch, Late 2015)"}, {"iMac18,1",0,"iMac (21.5-inch, 2017)"}, {"iMac18,2",0,"iMac (Retina 4K, 21.5-inch, 2017)"},
    {"iMac18,3",0,"iMac (Retina 5K, 27-inch, 2017)"}, {"iMac19,1",0,"iMac (Retina 5K, 27-inch, 2019)"}, {"iMac19,2",0,"iMac (Retina 4K, 21.5-inch, 2019)"}, {"iMac20,1",0,"iMac (Retina 5K, 27-inch, 2020)"},
    {"iMac20,2",0,"iMac (Retina 5K, 27-inch, 2020)"}, {"iMacPro1,1",0,"iMac Pro (2017)"},
    {"Macmini1,1",0,"Mac mini (2006)"}, {"Macmini2,1",0,"Mac mini (Mid 2007)"}, {"Macmini3,1",0,"Mac mini (2009)"}, {"Macmini4,1",0,"Mac mini (Mid 2010)"}, {"Macmini5,1",0,"Mac mini (Mid 2011)"},
    {"Macmini5,2",0,"Mac mini (Mid 2011)"}, {"Macmini5,3",0,"Mac mini (Mid 2011)"}, {"Macmini6,1",0,"Mac mini (Late 2012)"}, {"Macmini6,2",0,"Mac mini (Late 2012)"}, {"Macmini7,1",0,"Mac mini (Late 2014)"}, {"Macmini8,1",0,"Mac mini (2018)"},
    {"MacPro1,1",0,"Mac Pro (2006)"}, {"MacPro2,1",0,"Mac Pro (2007)"}, {"MacPro3,1",0,"Mac Pro (Early 2008)"}, {"MacPro4,1",0,"Mac Pro (Early 2009)"}, {"MacPro5,1",0,"Mac Pro (2010)"}, {"MacPro6,1",0,"Mac Pro (Late 2013)"},
    {"MacPro7,1",0,"Mac Pro (2019)"}, {"Xserve1,1",0,"Xserve (Late 2006)"}, {"Xserve2,1",0,"Xserve (Early 2008)"}, {"Xserve3,1",0,"Xserve (Early 2009)"},
};
static const char *rt_mac_marketing(const char *id, const char *cpu) {	/* 0: not in the list */
    for (unsigned i = 0; i < sizeof rt_mac_models / sizeof *rt_mac_models; i++) {
        if (strcmp(id, rt_mac_models[i].id)) continue;
        const char *c = rt_mac_models[i].cpus;
        if (!c) return rt_mac_models[i].name;
        while (*c) {
            char t[12]; int n = 0;
            while (*c && *c != ' ' && n < 11) t[n++] = *c++;
            t[n] = 0; while (*c == ' ') c++;
            if (strstr(cpu, t)) return rt_mac_models[i].name;
        }
    }
    return 0;
}
