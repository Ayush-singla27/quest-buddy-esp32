#include <Arduino.h>

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

#include <LittleFS.h>
#include <TJpg_Decoder.h>

#include <TFT_eSPI.h>

#include <WiFiManager.h>
#include <Preferences.h>

// =====================================
// TFT
// =====================================

TFT_eSPI tft = TFT_eSPI();

// =====================================
// Display
// =====================================

#define SCREEN_W 240
#define SCREEN_H 320

// =====================================
// Buttons
// =====================================

#define DOWN_BUTTON_PIN  15
#define UP_BUTTON_PIN     4
#define ENTER_BUTTON_PIN 22

// =====================================
// Interrupt flag for ENTER button
// Set in ISR, cleared after handling
// =====================================

volatile bool enterPressed = false;

void IRAM_ATTR onEnterPressed()
{
    enterPressed = true;
}

// =====================================
// Credentials (filled at runtime)
// =====================================

char notionApiKey[60] = "";
char notionDbId[40]   = "";

// =====================================
// Task storage
// =====================================

#define MAX_TASKS 20

String tasks[MAX_TASKS];

String pageIds[MAX_TASKS];

int taskCount = 0;

int currentTask = 0;

void fetchTodos();

#define REFRESH_INTERVAL_MS 10000

unsigned long lastFetchTime = 0;

// =====================================
// MJPEG Animation
// =====================================

#define VIDEO_W 90
#define VIDEO_H 120

#define MAX_JPG_SIZE 25000

File mjpegFile;
File mjpegFinalFile;
File mjpegLoopFile;

uint8_t* jpgBuf = nullptr;

static uint16_t frameBuffer[
    VIDEO_W * VIDEO_H
];

// =====================================
// Load saved Notion creds from flash
// Returns true if creds exist
// =====================================

bool loadNotionCreds()
{
    Preferences prefs;

    prefs.begin("notion", true);

    String key = prefs.getString("apiKey", "");
    String db  = prefs.getString("dbId",   "");

    prefs.end();

    if (key.length() == 0 || db.length() == 0)
    {
        return false;
    }

    key.toCharArray(notionApiKey, sizeof(notionApiKey));
    db.toCharArray(notionDbId,   sizeof(notionDbId));

    return true;
}

// =====================================
// Save Notion creds to flash
// =====================================

void saveNotionCreds(
    const char* key,
    const char* db
)
{
    Preferences prefs;

    prefs.begin("notion", false);

    prefs.putString("apiKey", key);
    prefs.putString("dbId",   db);

    prefs.end();
}

// =====================================
// JPEG decoder callback
// =====================================

bool tft_output(
    int16_t x,
    int16_t y,
    uint16_t w,
    uint16_t h,
    uint16_t* bitmap
)
{
    for (uint16_t row = 0; row < h; row++)
    {
        memcpy(
            &frameBuffer[
                (y + row) * VIDEO_W + x
            ],
            bitmap + row * w,
            w * 2
        );
    }

    return true;
}

// =====================================
// Draw scaled MJPEG frame
// =====================================

void drawScaledFrame()
{
    const int scaledW = VIDEO_W * 2;
    const int scaledH = VIDEO_H * 2;

    const int offsetX =
        (SCREEN_W - scaledW) / 2;

    const int offsetY =
        (SCREEN_H - scaledH) / 2;

    static uint16_t lineBuf[
        VIDEO_W * 2 * 2
    ];

    tft.startWrite();

    for (int y = 0; y < VIDEO_H; y++)
    {
        uint16_t* src =
            &frameBuffer[
                y * VIDEO_W
            ];

        for (int x = 0; x < VIDEO_W; x++)
        {
            uint16_t p = src[x];

            int xx = x * 2;

            lineBuf[xx]     = p;
            lineBuf[xx + 1] = p;

            lineBuf[scaledW + xx]     = p;
            lineBuf[scaledW + xx + 1] = p;
        }

        tft.pushImage(
            offsetX,
            offsetY + y * 2,
            scaledW,
            2,
            lineBuf
        );
    }

    tft.endWrite();
}

// =====================================
// Read MJPEG frame
// =====================================

bool readFrame(File& f)
{
    uint32_t size = 0;

    if (
        f.read(
            (uint8_t*)&size,
            4
        ) != 4
    )
    {
        return false;
    }

    // Big endian -> little endian
    size =
        ((size & 0x000000FF) << 24) |
        ((size & 0x0000FF00) << 8)  |
        ((size & 0x00FF0000) >> 8)  |
        ((size & 0xFF000000) >> 24);

    if (size > MAX_JPG_SIZE)
    {
        return false;
    }

    if (
        f.read(jpgBuf, size) != size
    )
    {
        return false;
    }

    TJpgDec.drawJpg(
        0,
        0,
        jpgBuf,
        size
    );

    drawScaledFrame();

    return true;
}

// =====================================
// Play completion animation (single task)
// =====================================

void playCompletionAnimation()
{
    tft.fillScreen(TFT_BLACK);

    mjpegFile.seek(0);

    while (readFrame(mjpegFile))
    {
        // plays through once
    }

    mjpegFile.seek(0);
}

// =====================================
// Play final video once, then loop
// Button press detected via interrupt flag
// =====================================

void playFinalThenLoop()
{
    tft.fillScreen(TFT_BLACK);

    // Clear any stale interrupt press that happened
    // before we entered this state
    enterPressed = false;

    // Play video-final once
    mjpegFinalFile.seek(0);

    while (readFrame(mjpegFinalFile))
    {
        // plays through once
    }

    // Loop video-loop indefinitely until button pressed
    while (true)
    {
        mjpegLoopFile.seek(0);

        while (readFrame(mjpegLoopFile))
        {
            // Check interrupt flag — set by ISR even
            // during blocking frame decode
            if (enterPressed)
            {
                enterPressed = false;

                Serial.println("ENTER detected via interrupt");

                fetchTodos();

                if (taskCount != 0)
                {
                    // Wait for physical button release
                    // before returning to loop()
                    while (digitalRead(ENTER_BUTTON_PIN) == LOW)
                    {
                        delay(10);
                    }

                    delay(50);

                    return;
                }

                // No new tasks — re-play final video
                mjpegFinalFile.seek(0);

                while (readFrame(mjpegFinalFile))
                {
                    // plays through once
                }

                // Restart loop video from top
                break;
            }
        }
    }
}

// =====================================
// Draw UI
// =====================================

void drawTask()
{
    tft.fillScreen(TFT_BLACK);

    int centerX =
        SCREEN_W / 2;

    tft.setTextDatum(MC_DATUM);

    if (taskCount == 0)
    {
        tft.setTextColor(TFT_WHITE);

        tft.setTextFont(4);

        tft.drawCentreString(
            "No Tasks",
            centerX,
            SCREEN_H / 2,
            4
        );

        return;
    }

    tft.setTextColor(TFT_GREEN);

    tft.setTextFont(4);

    tft.drawCentreString(
        "NOTION",
        centerX,
        28,
        4
    );

    tft.setTextColor(TFT_DARKGREY);

    tft.setTextFont(2);

    String counter =
        String(currentTask + 1) +
        " / " +
        String(taskCount);

    tft.drawCentreString(
        counter,
        centerX,
        62,
        2
    );

    int boxSize = 34;

    int boxX =
        centerX - (boxSize / 2);

    int boxY = 100;

    tft.drawRect(
        boxX,
        boxY,
        boxSize,
        boxSize,
        TFT_WHITE
    );

    tft.setTextColor(TFT_WHITE);

    tft.setTextFont(4);

    String text =
        tasks[currentTask];

    String lines[6];

    int lineCount = 0;

    while (
        text.length() > 0 &&
        lineCount < 6
    )
    {
        if (text.length() <= 15)
        {
            lines[lineCount++] =
                text;

            break;
        }

        int split =
            text.lastIndexOf(
                ' ',
                15
            );

        if (split == -1)
        {
            split = 15;
        }

        lines[lineCount++] =
            text.substring(
                0,
                split
            );

        text =
            text.substring(
                split + 1
            );
    }

    int totalHeight =
        lineCount * 30;

    int startY =
        190 - (totalHeight / 2);

    for (int i = 0; i < lineCount; i++)
    {
        tft.drawCentreString(
            lines[i],
            centerX,
            startY + (i * 30),
            4
        );
    }
}

// =====================================
// Mark task done in Notion
// =====================================

void markTaskDone(
    String pageId
)
{
    WiFiClientSecure client;

    client.setInsecure();

    HTTPClient http;

    String url =
        "https://api.notion.com/v1/pages/" +
        pageId;

    http.begin(client, url);

    http.addHeader(
        "Authorization",
        String("Bearer ") + notionApiKey
    );

    http.addHeader(
        "Notion-Version",
        "2022-06-28"
    );

    http.addHeader(
        "Content-Type",
        "application/json"
    );

    String body =
        "{\"properties\":{\"Done\":{\"checkbox\":true}}}";

    int httpCode = http.PATCH(body);

    Serial.printf("PATCH Status: %d\n", httpCode);

    http.end();
}

// =====================================
// Fetch tasks
// =====================================

void fetchTodos()
{
    // Guard: skip if Notion creds not set
    if (
        strlen(notionApiKey) == 0 ||
        strlen(notionDbId) == 0
    )
    {
        Serial.println(
            "Notion creds not set, skipping fetch"
        );

        tft.fillScreen(TFT_BLACK);

        tft.setTextDatum(MC_DATUM);

        tft.setTextColor(TFT_YELLOW);

        tft.setTextFont(2);

        tft.drawCentreString(
            "No Notion creds.",
            SCREEN_W / 2,
            SCREEN_H / 2 - 20,
            2
        );

        tft.drawCentreString(
            "Hold UP + reboot",
            SCREEN_W / 2,
            SCREEN_H / 2 + 10,
            2
        );

        tft.drawCentreString(
            "to reconfigure.",
            SCREEN_W / 2,
            SCREEN_H / 2 + 30,
            2
        );

        return;
    }

    taskCount = 0;

    currentTask = 0;

    WiFiClientSecure client;

    client.setInsecure();

    HTTPClient http;

    String url =
        String(
            "https://api.notion.com/v1/databases/"
        ) +
        notionDbId +
        "/query";

    http.begin(client, url);

    http.addHeader(
        "Authorization",
        String("Bearer ") + notionApiKey
    );

    http.addHeader(
        "Notion-Version",
        "2022-06-28"
    );

    http.addHeader(
        "Content-Type",
        "application/json"
    );

    String body =
        "{\"filter\":{\"property\":\"Done\",\"checkbox\":{\"equals\":false}}}";

    int httpCode = http.POST(body);

    Serial.printf("HTTP Status: %d\n", httpCode);

    if (httpCode != 200)
    {
        Serial.println("Notion request failed");

        http.end();

        drawTask();

        return;
    }

    String payload = http.getString();

    http.end();

    JsonDocument doc;

    DeserializationError err =
        deserializeJson(doc, payload);

    if (err)
    {
        Serial.println("JSON parse failed");

        drawTask();

        return;
    }

    JsonArray results =
        doc["results"].as<JsonArray>();

    for (JsonObject page : results)
    {
        if (taskCount >= MAX_TASKS)
        {
            break;
        }

        tasks[taskCount] =
            page["properties"]["Name"]
                ["title"][0]
                ["plain_text"]
                    .as<String>();

        pageIds[taskCount] =
            page["id"].as<String>();

        Serial.println(tasks[taskCount]);

        taskCount++;
    }

    drawTask();
}

// =====================================
// Run WiFiManager portal
// =====================================

void runPortal()
{
    WiFiManagerParameter paramApiKey(
        "apikey",
        "Notion API Key",
        notionApiKey,
        59
    );

    WiFiManagerParameter paramDbId(
        "dbid",
        "Notion Database ID",
        notionDbId,
        39
    );

    WiFiManager wm;

    wm.addParameter(&paramApiKey);
    wm.addParameter(&paramDbId);

    wm.setConfigPortalTimeout(0);

    wm.setAPCallback([](WiFiManager* wm)
    {
        tft.fillScreen(TFT_BLACK);

        tft.setTextDatum(MC_DATUM);

        tft.setTextColor(TFT_WHITE);

        tft.setTextFont(2);

        tft.drawCentreString(
            "Connect to WiFi AP:",
            SCREEN_W / 2,
            SCREEN_H / 2 - 50,
            2
        );

        tft.setTextColor(TFT_GREEN);

        tft.setTextFont(4);

        tft.drawCentreString(
            "QuestBuddy",
            SCREEN_W / 2,
            SCREEN_H / 2 - 15,
            4
        );

        tft.setTextColor(TFT_DARKGREY);

        tft.setTextFont(2);

        tft.drawCentreString(
            "then open 192.168.4.1",
            SCREEN_W / 2,
            SCREEN_H / 2 + 25,
            2
        );

        tft.drawCentreString(
            "fill in Notion creds",
            SCREEN_W / 2,
            SCREEN_H / 2 + 45,
            2
        );
    });

    // Always force portal — wipe saved WiFi
    wm.resetSettings();

    wm.startConfigPortal("QuestBuddy");

    String newKey = paramApiKey.getValue();
    String newDb  = paramDbId.getValue();

    if (newKey.length() > 0 && newDb.length() > 0)
    {
        saveNotionCreds(
            newKey.c_str(),
            newDb.c_str()
        );

        newKey.toCharArray(
            notionApiKey,
            sizeof(notionApiKey)
        );

        newDb.toCharArray(
            notionDbId,
            sizeof(notionDbId)
        );
    }
}

// =====================================
// Setup
// =====================================

void setup()
{
    Serial.begin(115200);

    // =====================================
    // Buttons
    // =====================================

    pinMode(DOWN_BUTTON_PIN,  INPUT_PULLUP);
    pinMode(UP_BUTTON_PIN,    INPUT_PULLUP);
    pinMode(ENTER_BUTTON_PIN, INPUT_PULLUP);

    // Attach interrupt to ENTER button
    // FALLING = pin goes HIGH->LOW when pressed
    attachInterrupt(
        digitalPinToInterrupt(ENTER_BUTTON_PIN),
        onEnterPressed,
        FALLING
    );

    // =====================================
    // TFT
    // =====================================

    tft.init();

    tft.setRotation(3);

    tft.fillScreen(TFT_BLACK);

    tft.startWrite();

    tft.writecommand(0x36);

    tft.writedata(0x28);

    tft.endWrite();

    // =====================================
    // LittleFS
    // =====================================

    if (!LittleFS.begin(true))
    {
        Serial.println("LittleFS failed");

        while (1);
    }

    // =====================================
    // JPEG decoder
    // =====================================

    jpgBuf = (uint8_t*)malloc(MAX_JPG_SIZE);

    if (!jpgBuf)
    {
        Serial.println("JPEG alloc failed");

        while (1);
    }

    TJpgDec.setJpgScale(1);

    TJpgDec.setSwapBytes(true);

    TJpgDec.setCallback(tft_output);

    // =====================================
    // Open MJPEG files
    // =====================================

    mjpegFile = LittleFS.open("/video.mjpg", "r");

    if (!mjpegFile)
    {
        Serial.println("video.mjpg missing");

        while (1);
    }

    mjpegFinalFile = LittleFS.open(
        "/video-final.mjpg", "r"
    );

    if (!mjpegFinalFile)
    {
        Serial.println("video-final.mjpg missing");

        while (1);
    }

    mjpegLoopFile = LittleFS.open(
        "/video-loop.mjpg", "r"
    );

    if (!mjpegLoopFile)
    {
        Serial.println("video-loop.mjpg missing");

        while (1);
    }

    // =====================================
    // Hold UP on boot to reset everything
    // =====================================

    if (digitalRead(UP_BUTTON_PIN) == LOW)
    {
        tft.setTextDatum(MC_DATUM);

        tft.setTextColor(TFT_RED);

        tft.setTextFont(4);

        tft.drawCentreString(
            "Resetting...",
            SCREEN_W / 2,
            SCREEN_H / 2,
            4
        );

        Preferences prefs;

        prefs.begin("notion", false);

        prefs.clear();

        prefs.end();

        delay(1500);

        tft.fillScreen(TFT_BLACK);

        runPortal();
    }
    else
    {
        // =====================================
        // Load saved Notion creds
        // If missing, force portal
        // =====================================

        bool haveCreds = loadNotionCreds();

        if (!haveCreds)
        {
            Serial.println(
                "No Notion creds found, launching portal"
            );

            runPortal();
        }
        else
        {
            // Creds exist — connect with saved WiFi

            WiFiManager wm;

            wm.setConfigPortalTimeout(0);

            wm.setAPCallback([](WiFiManager* wm)
            {
                tft.fillScreen(TFT_BLACK);

                tft.setTextDatum(MC_DATUM);

                tft.setTextColor(TFT_WHITE);

                tft.setTextFont(2);

                tft.drawCentreString(
                    "Connect to WiFi AP:",
                    SCREEN_W / 2,
                    SCREEN_H / 2 - 30,
                    2
                );

                tft.setTextColor(TFT_GREEN);

                tft.setTextFont(4);

                tft.drawCentreString(
                    "QuestBuddy",
                    SCREEN_W / 2,
                    SCREEN_H / 2,
                    4
                );

                tft.setTextColor(TFT_DARKGREY);

                tft.setTextFont(2);

                tft.drawCentreString(
                    "open 192.168.4.1",
                    SCREEN_W / 2,
                    SCREEN_H / 2 + 35,
                    2
                );
            });

            bool connected = wm.autoConnect(
                "QuestBuddy"
            );

            if (!connected)
            {
                Serial.println(
                    "WiFiManager failed, restarting"
                );

                ESP.restart();
            }
        }
    }

    // =====================================
    // Connected
    // =====================================

    Serial.println("WiFi Connected");

    tft.fillScreen(TFT_BLACK);

    tft.setTextDatum(MC_DATUM);

    tft.setTextColor(TFT_GREEN);

    tft.setTextFont(4);

    tft.drawCentreString(
        "Connected!",
        SCREEN_W / 2,
        SCREEN_H / 2,
        4
    );

    delay(800);

    // =====================================
    // Fetch tasks
    // =====================================

    lastFetchTime = millis();

    fetchTodos();
}

// =====================================
// Loop
// =====================================

void loop()
{
    // =====================================
    // Auto-refresh every 10 seconds
    // =====================================

    unsigned long now = millis();

    if (now - lastFetchTime >= REFRESH_INTERVAL_MS)
    {
        lastFetchTime = now;

        fetchTodos();

        if (taskCount == 0)
        {
            playFinalThenLoop();
        }
    }

    // =====================================
    // DOWN
    // =====================================

    if (digitalRead(DOWN_BUTTON_PIN) == LOW)
    {
        if (taskCount > 0)
        {
            currentTask++;

            if (currentTask >= taskCount)
            {
                currentTask = 0;
            }

            drawTask();
        }

        delay(200);
    }

    // =====================================
    // UP
    // =====================================

    if (digitalRead(UP_BUTTON_PIN) == LOW)
    {
        if (taskCount > 0)
        {
            currentTask--;

            if (currentTask < 0)
            {
                currentTask = taskCount - 1;
            }

            drawTask();
        }

        delay(200);
    }

    // =====================================
    // ENTER — check both interrupt flag
    // and direct read for responsiveness
    // =====================================

    if (enterPressed || digitalRead(ENTER_BUTTON_PIN) == LOW)
    {
        enterPressed = false;

        if (taskCount > 0)
        {
            int centerX = SCREEN_W / 2;

            int boxSize = 34;

            int boxX = centerX - (boxSize / 2);

            int boxY = 100;

            tft.drawLine(
                boxX + 8,
                boxY + 18,
                boxX + 15,
                boxY + 25,
                TFT_GREEN
            );

            tft.drawLine(
                boxX + 15,
                boxY + 25,
                boxX + 27,
                boxY + 10,
                TFT_GREEN
            );

            markTaskDone(pageIds[currentTask]);

            playCompletionAnimation();

            fetchTodos();

            lastFetchTime = millis();

            if (taskCount == 0)
            {
                playFinalThenLoop();
            }
        }

        // Wait for release before next poll
        while (digitalRead(ENTER_BUTTON_PIN) == LOW)
        {
            delay(10);
        }

        delay(50);
    }
}