// Link probe: does the whole giac port resolve, and how big is it?
extern "C" int giac_link_probe(void) { return 0; }

extern "C" void app_main(void) { giac_link_probe(); }
