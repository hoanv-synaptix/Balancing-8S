const puppeteer = require('puppeteer');
const path = require('path');

(async () => {
    try {
        const browser = await puppeteer.launch();
        const page = await browser.newPage();
        
        await page.setViewport({ width: 800, height: 600, deviceScaleFactor: 1 });
        
        const fileUrl = 'file://' + path.join(__dirname, 'bms_bamboo_ui_static_template.html').replace(/\\/g, '/');
        await page.goto(fileUrl, { waitUntil: 'networkidle0' });

        // Inject CSS to adjust height to exactly 272px and remove shadows
        await page.addStyleTag({ content: `
            #dwin-screen { 
                height: 272px !important; 
                box-shadow: none !important; 
                border-radius: 0 !important;
            }
        ` });
        
        const views = [
            { id: 'overview', name: '01_overview' },
            { id: 'voltage', name: '02_voltage' },
            { id: 'temperature', name: '03_temperature' },
            { id: 'resistance', name: '04_resistance' },
            { id: 'settings', name: '05_settings' }
        ];

        for (const view of views) {
            await page.evaluate((viewId) => {
                const tabs = document.querySelectorAll('.tab-btn');
                const tabMap = {
                    'overview': 0,
                    'voltage': 1,
                    'temperature': 2,
                    'resistance': 3,
                    'settings': 4
                };
                const targetTab = tabs[tabMap[viewId]];
                if (targetTab) targetTab.click();
            }, view.id);

            await new Promise(r => setTimeout(r, 300)); // wait for UI render

            const element = await page.$('#dwin-screen');
            const boundingBox = await element.boundingBox();
            
            // Just to be extremely sure the screenshot is exactly 480x272
            await element.screenshot({ 
                path: path.join(__dirname, `${view.name}.png`),
                clip: {
                    x: boundingBox.x,
                    y: boundingBox.y,
                    width: 480,
                    height: 272
                }
            });
            console.log(`Saved ${view.name}.png (480x272)`);
        }

        await browser.close();
        console.log("All screenshots generated successfully!");
    } catch (e) {
        console.error("Error:", e);
    }
})();
