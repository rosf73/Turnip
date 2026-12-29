# net.c is the robot's own, with the same networks.
idf_component_register(SRCS "main.c" "../../../main/net.c" "../../../main/known_wifi.c" INCLUDE_DIRS "." "../../../main")
