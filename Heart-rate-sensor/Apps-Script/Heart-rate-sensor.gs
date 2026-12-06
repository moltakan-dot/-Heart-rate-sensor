function doGet(e) {
  try {
    var ss = SpreadsheetApp.getActiveSpreadsheet();
    var sheet = ss.getSheets()[0]; // บันทึกลงแท็บแรกสุด (ซ้ายมือสุด) เสมอ

    // สร้างหัวตารางให้อัตโนมัติหากชีทยังว่างเปล่า
    if (sheet.getLastRow() === 0) {
      sheet.appendRow(["วันที่ (Date)", "เวลา (Time)", "ชีพจร (BPM)", "สถานะ (Status)"]);
    }

    // รับค่าจากบอร์ด ESP8266
    var bpm = e && e.parameter ? e.parameter.bpm : null;
    var status = e && e.parameter ? e.parameter.status : "";

    if (bpm) {
      var now = new Date();
      var dateStr = Utilities.formatDate(now, "Asia/Bangkok", "yyyy-MM-dd");
      var timeStr = Utilities.formatDate(now, "Asia/Bangkok", "HH:mm:ss");

      // เพิ่มแถวข้อมูลใหม่ลงในชีท
      sheet.appendRow([dateStr, timeStr, Number(bpm), status]);
      return ContentService.createTextOutput("OK");
    } else {
      return ContentService.createTextOutput("Ready: No BPM data sent");
    }
  } catch (error) {
    return ContentService.createTextOutput("Error: " + error.message);
  }
}
