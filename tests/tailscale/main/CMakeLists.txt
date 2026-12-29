# net.c is the robot's own: the Wi-Fi at home, or the hotspot of the phone.
idf_component_register(SRCS "main.c" "../../../main/net.c" INCLUDE_DIRS "." "../../../main")
