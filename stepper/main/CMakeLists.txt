idf_component_register(
    SRCS "main.c" "motion.c" "console.c" "tmc2209.c" "wifi_ap.c" "web_server.c"
    INCLUDE_DIRS "."
    EMBED_FILES "www/index.html" "www/app.js" "www/style.css"
)
