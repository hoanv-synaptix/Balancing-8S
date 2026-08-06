const puppeteer = require('puppeteer-core');
const fs = require('fs');
const path = require('path');
const Jimp = require('jimp');

const CHROME_PATHS = [
    'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
    'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe',
    'C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe'
];

async function run() {
    let executablePath = '';
    for (const p of CHROME_PATHS) {
        if (fs.existsSync(p)) {
            executablePath = p;
            break;
        }
    }

    if (!executablePath) {
        console.error('Could not find Chrome or Edge installation.');
        process.exit(1);
    }

    console.log(`Using browser: ${executablePath}`);

    const browser = await puppeteer.launch({
        executablePath,
        headless: "new",
        defaultViewport: {
            width: 480,
            height: 270,
            deviceScaleFactor: 1
        }
    });

    const page = await browser.newPage();
    const htmlPath = 'file:///D:/Projects/PWM/UI/bms_bamboo_ui_static_template.html';
    await page.goto(htmlPath, { waitUntil: 'networkidle0' });

    const tabs = [
        { name: '00_Overview', index: 0 },
        { name: '01_Voltage', index: 1 },
        { name: '02_Temperature', index: 2 },
        { name: '03_Resistance', index: 3 },
        { name: '04_Settings', index: 4 }
    ];

    for (const tab of tabs) {
        console.log(`Capturing ${tab.name}...`);
        
        // Click the corresponding tab
        await page.evaluate((idx) => {
            document.querySelectorAll('.tab-btn')[idx].click();
        }, tab.index);

        // Wait a bit for render
        await new Promise(r => setTimeout(r, 200));

        // Screenshot the specific div #dwin-screen
        const element = await page.$('#dwin-screen');
        const pngBuffer = await element.screenshot({ type: 'png' });

        // Convert PNG to BMP using Jimp
        const image = await Jimp.read(pngBuffer);
        const bmpPath = path.join('D:\\Projects\\PWM\\UI', `${tab.name}.bmp`);
        await image.writeAsync(bmpPath);
        
        console.log(`Saved ${bmpPath}`);
    }

    await browser.close();
    console.log('All done!');
}

run().catch(console.error);
