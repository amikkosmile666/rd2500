import sys
import serial
import serial.tools.list_ports
import webbrowser
from PySide6.QtWidgets import (QApplication, QMainWindow, QWidget, QVBoxLayout,
                               QHBoxLayout, QGridLayout, QLabel, QPushButton,
                               QLineEdit, QComboBox, QTextEdit, QGroupBox,
                               QSpinBox, QTabWidget, QFileDialog, QMessageBox,
                               QListWidget, QListWidgetItem)
from PySide6.QtCore import QTimer, QThread, Signal, QDateTime

# ======================= ПОТОК ДЛЯ ЧТЕНИЯ СЕРИЙНОГО ПОРТА =======================
class SerialThread(QThread):
    data_received = Signal(str)
    error_occurred = Signal(str)

    def __init__(self, port, baudrate=115200):
        super().__init__()
        self.port = port
        self.baudrate = baudrate
        self.serial = None
        self.running = False

    def run(self):
        try:
            self.serial = serial.Serial(self.port, self.baudrate, timeout=0.01)
            self.serial.reset_input_buffer()
            self.serial.reset_output_buffer()
            self.running = True
            while self.running:
                if self.serial.in_waiting:
                    line = self.serial.readline().decode('utf-8', errors='ignore').strip()
                    if line:
                        self.data_received.emit(line)
                self.msleep(5)
        except Exception as e:
            self.error_occurred.emit(str(e))

    def send_command(self, cmd):
        if self.serial and self.serial.is_open:
            self.serial.write((cmd + "\n").encode())

    def stop(self):
        self.running = False
        if self.serial and self.serial.is_open:
            self.serial.close()
        self.wait()


# ======================= ГЛАВНОЕ ОКНО ПРИЛОЖЕНИЯ =======================
class RD25App(QMainWindow):
    def __init__(self):
        super().__init__()
        self.serial_thread = None
        self.sensors_data = [[None, None] for _ in range(8)]
        self.sensors_present = [False] * 8
        self.file_list = []
        self.downloading_file = None
        self.log_file_content = []
        self.remaining_seconds = 0
        self.last_sensor_update = 0
        self.initUI()

        # Таймер для принудительной очистки лога (каждые 10 секунд)
        self.cleanup_timer = QTimer()
        self.cleanup_timer.timeout.connect(self.force_log_cleanup)
        self.cleanup_timer.start(10000)

    # ----------------------- Принудительная очистка лога до 100 строк -----------------------
    def force_log_cleanup(self):
        """Оставляет только последние 100 строк в логе"""
        MAX_LOG_LINES = 100
        doc = self.log_text.document()
        if doc.blockCount() > MAX_LOG_LINES:
            cursor = self.log_text.textCursor()
            cursor.movePosition(cursor.Start)
            cursor.movePosition(cursor.Down, cursor.KeepAnchor, doc.blockCount() - MAX_LOG_LINES)
            cursor.removeSelectedText()

    def add_log(self, msg):
        """Добавляет сообщение в лог (без автоматической очистки, она по таймеру)"""
        self.log_text.append(msg)

    # ----------------------- Очистка данных датчиков при отключении -----------------------
    def clear_sensors_data(self):
        for i in range(8):
            t_lbl, h_lbl, s_lbl = self.sensor_labels[i]
            t_lbl.setText("Темп: ---")
            h_lbl.setText("Влаж: ---")
            s_lbl.setText("Статус: нет")
            s_lbl.setStyleSheet("color: red;")
            self.sensors_present[i] = False
            self.sensors_data[i] = [None, None]

    # ----------------------- Инициализация интерфейса -----------------------
    def initUI(self):
        self.setWindowTitle("RD25 - Управление измерителем")
        self.setGeometry(100, 100, 1100, 800)

        central = QWidget()
        self.setCentralWidget(central)
        main_layout = QVBoxLayout(central)

        # Панель подключения
        port_layout = QHBoxLayout()
        port_layout.addWidget(QLabel("COM-порт:"))
        self.port_combo = QComboBox()
        self.refresh_ports()
        port_layout.addWidget(self.port_combo)
        self.refresh_btn = QPushButton("Обновить")
        self.refresh_btn.clicked.connect(self.refresh_ports)
        port_layout.addWidget(self.refresh_btn)
        self.connect_btn = QPushButton("Подключиться")
        self.connect_btn.clicked.connect(self.toggle_connection)
        port_layout.addWidget(self.connect_btn)
        self.status_label = QLabel("Не подключено")
        self.status_label.setStyleSheet("color: red;")
        port_layout.addWidget(self.status_label)
        port_layout.addStretch()
        main_layout.addLayout(port_layout)

        # Вкладки
        tabs = QTabWidget()
        main_layout.addWidget(tabs)

        # ==================== ВКЛАДКА "ДАТЧИКИ" ====================
        sensors_tab = QWidget()
        tabs.addTab(sensors_tab, "Датчики")
        sensors_layout = QGridLayout(sensors_tab)

        interval_group = QGroupBox("Настройка интервала опроса")
        interval_layout = QHBoxLayout(interval_group)
        interval_layout.addWidget(QLabel("Интервал (сек):"))
        self.poll_spin = QSpinBox()
        self.poll_spin.setRange(1, 86400)
        self.poll_spin.setValue(1)
        self.poll_spin.valueChanged.connect(self.on_poll_interval_changed)
        interval_layout.addWidget(self.poll_spin)
        sensors_layout.addWidget(interval_group, 0, 0, 1, 4)

        # Карточки датчиков
        self.sensor_labels = []
        for i in range(8):
            gb = QGroupBox(f"Канал {i+1}")
            vb = QVBoxLayout()
            t_lbl = QLabel("Темп: ---")
            h_lbl = QLabel("Влаж: ---")
            s_lbl = QLabel("Статус: ---")
            vb.addWidget(t_lbl)
            vb.addWidget(h_lbl)
            vb.addWidget(s_lbl)
            gb.setLayout(vb)
            sensors_layout.addWidget(gb, i//4+1, i%4)
            self.sensor_labels.append((t_lbl, h_lbl, s_lbl))

        btn_layout = QHBoxLayout()
        self.read_btn = QPushButton("Прочитать сейчас")
        self.read_btn.clicked.connect(lambda: self.send("READ_SENSORS_NOW"))
        self.scan_btn = QPushButton("Сканировать датчики")
        self.scan_btn.clicked.connect(lambda: self.send("SCAN_SENSORS"))
        btn_layout.addWidget(self.read_btn)
        btn_layout.addWidget(self.scan_btn)
        sensors_layout.addLayout(btn_layout, 3, 0, 1, 4)

        # ==================== ВКЛАДКА "ЗАПИСЬ ДАННЫХ" ====================
        log_tab = QWidget()
        tabs.addTab(log_tab, "Запись данных")
        log_layout = QVBoxLayout(log_tab)

        log_settings = QGroupBox("Настройки записи")
        log_settings_layout = QGridLayout(log_settings)
        log_settings_layout.addWidget(QLabel("Интервал записи (сек):"), 0, 0)
        self.log_int_spin = QSpinBox()
        self.log_int_spin.setRange(1, 86400)
        self.log_int_spin.setValue(60)
        self.log_int_spin.valueChanged.connect(self.on_log_interval_changed)
        log_settings_layout.addWidget(self.log_int_spin, 0, 1)

        log_settings_layout.addWidget(QLabel("Длительность записи (сек, 0=беск.):"), 1, 0)
        self.log_dur_spin = QSpinBox()
        self.log_dur_spin.setRange(0, 86400*365)
        self.log_dur_spin.setValue(0)
        self.log_dur_spin.valueChanged.connect(self.on_log_duration_changed)
        log_settings_layout.addWidget(self.log_dur_spin, 1, 1)

        self.remaining_label = QLabel("Осталось: --")
        self.remaining_label.setStyleSheet("font-weight: bold; font-size: 14px;")
        log_settings_layout.addWidget(self.remaining_label, 2, 0, 1, 2)

        log_btn_layout = QHBoxLayout()
        self.start_log_btn = QPushButton("Запустить запись")
        self.start_log_btn.clicked.connect(self.start_logging)
        self.stop_log_btn = QPushButton("Остановить запись")
        self.stop_log_btn.clicked.connect(lambda: self.send("STOP_LOGGING"))
        log_btn_layout.addWidget(self.start_log_btn)
        log_btn_layout.addWidget(self.stop_log_btn)
        log_settings_layout.addLayout(log_btn_layout, 3, 0, 1, 2)

        log_layout.addWidget(log_settings)

        # Файлы данных
        file_group = QGroupBox("Файлы данных на устройстве")
        file_layout = QVBoxLayout(file_group)
        file_buttons = QHBoxLayout()
        self.refresh_files_btn = QPushButton("Обновить список")
        self.refresh_files_btn.clicked.connect(self.refresh_file_list)
        self.download_selected_btn = QPushButton("Скачать выбранный")
        self.download_selected_btn.clicked.connect(self.download_selected_file)
        self.delete_all_btn = QPushButton("Удалить все файлы")
        self.delete_all_btn.clicked.connect(lambda: self.send("CLEAR_FILES"))
        file_buttons.addWidget(self.refresh_files_btn)
        file_buttons.addWidget(self.download_selected_btn)
        file_buttons.addWidget(self.delete_all_btn)
        file_layout.addLayout(file_buttons)

        self.file_list_widget = QListWidget()
        self.file_list_widget.itemDoubleClicked.connect(self.download_selected_file)
        file_layout.addWidget(self.file_list_widget)
        log_layout.addWidget(file_group)

        # Лог сообщений
        log_messages = QGroupBox("Системные сообщения")
        msg_layout = QVBoxLayout(log_messages)
        self.log_text = QTextEdit()
        self.log_text.setReadOnly(True)
        msg_layout.addWidget(self.log_text)
        log_layout.addWidget(log_messages)

        # ==================== ВКЛАДКА "WiFi" ====================
        wifi_tab = QWidget()
        tabs.addTab(wifi_tab, "WiFi")
        wifi_layout = QVBoxLayout(wifi_tab)

        wifi_grp = QGroupBox("Настройки WiFi")
        wifi_grid = QGridLayout(wifi_grp)
        wifi_grid.addWidget(QLabel("SSID:"), 0, 0)
        self.wifi_ssid = QLineEdit()
        wifi_grid.addWidget(self.wifi_ssid, 0, 1)
        wifi_grid.addWidget(QLabel("Пароль:"), 1, 0)
        self.wifi_pass = QLineEdit()
        self.wifi_pass.setEchoMode(QLineEdit.Password)
        wifi_grid.addWidget(self.wifi_pass, 1, 1)

        self.set_wifi_btn = QPushButton("Установить WiFi и перезагрузить")
        self.set_wifi_btn.clicked.connect(self.set_wifi)
        wifi_grid.addWidget(self.set_wifi_btn, 2, 0, 1, 2)

        self.clear_wifi_btn = QPushButton("Очистить сохранённый WiFi (перезагрузка)")
        self.clear_wifi_btn.clicked.connect(self.clear_wifi)
        wifi_grid.addWidget(self.clear_wifi_btn, 3, 0, 1, 2)

        self.reconnect_wifi_btn = QPushButton("Переподключить WiFi (без перезагрузки)")
        self.reconnect_wifi_btn.clicked.connect(lambda: self.send("RECONNECT_WIFI"))
        wifi_grid.addWidget(self.reconnect_wifi_btn, 4, 0, 1, 2)

        # Блок управления веб-сервером
        web_group = QGroupBox("Веб-сервер")
        web_layout = QVBoxLayout(web_group)

        status_layout = QHBoxLayout()
        status_layout.addWidget(QLabel("Статус:"))
        self.web_status_label = QLabel("STOPPED")
        self.web_status_label.setStyleSheet("color: red; font-weight: bold;")
        status_layout.addWidget(self.web_status_label)
        status_layout.addStretch()
        web_layout.addLayout(status_layout)

        btns_layout = QHBoxLayout()
        self.start_web_btn = QPushButton("Запустить веб-сервер")
        self.start_web_btn.clicked.connect(self.start_web_server)
        btns_layout.addWidget(self.start_web_btn)
        self.stop_web_btn = QPushButton("Остановить веб-сервер")
        self.stop_web_btn.clicked.connect(self.stop_web_server)
        btns_layout.addWidget(self.stop_web_btn)
        btns_layout.addStretch()
        web_layout.addLayout(btns_layout)

        wifi_grid.addWidget(web_group, 5, 0, 1, 2)

        self.ip_label = QLabel("IP адрес: --")
        self.ip_label.setStyleSheet("font-weight: bold; color: #2c3e50;")
        wifi_grid.addWidget(self.ip_label, 6, 0, 1, 2)

        self.ssid_label = QLabel("Текущий SSID: --")
        self.ssid_label.setStyleSheet("font-weight: bold; color: #2c3e50;")
        wifi_grid.addWidget(self.ssid_label, 7, 0, 1, 2)

        wifi_layout.addWidget(wifi_grp)
        wifi_layout.addStretch()

        # Таймеры
        self.status_timer = QTimer()
        self.status_timer.timeout.connect(self.request_status)
        self.status_timer.start(30000)          # каждые 30 секунд

        self.remaining_timer = QTimer()
        self.remaining_timer.timeout.connect(self.update_remaining_display)
        self.remaining_timer.start(1000)

    # ----------------------- Команды для веб-сервера -----------------------
    def start_web_server(self):
        self.send("START_WEB_SERVER")

    def stop_web_server(self):
        self.send("STOP_WEB_SERVER")

    # ----------------------- Работа с портами -----------------------
    def refresh_ports(self):
        self.port_combo.clear()
        for port in serial.tools.list_ports.comports():
            self.port_combo.addItem(port.device)

    def toggle_connection(self):
        if self.serial_thread is None:
            port = self.port_combo.currentText()
            if not port:
                QMessageBox.warning(self, "Ошибка", "Выберите COM-порт")
                return
            self.serial_thread = SerialThread(port)
            self.serial_thread.data_received.connect(self.handle_data)
            self.serial_thread.error_occurred.connect(self.handle_error)
            self.serial_thread.start()
            self.connect_btn.setText("Отключиться")
            self.status_label.setText("Подключено")
            self.status_label.setStyleSheet("color: green;")
            self.add_log(f"Подключено к {port}")
            QTimer.singleShot(500, lambda: self.send("GET_SETTINGS"))
            QTimer.singleShot(1000, lambda: self.send("READ_SENSORS_NOW"))
            QTimer.singleShot(1500, lambda: self.send("GET_IP"))
            self.refresh_file_list()
        else:
            self.serial_thread.stop()
            self.serial_thread = None
            self.connect_btn.setText("Подключиться")
            self.status_label.setText("Не подключено")
            self.status_label.setStyleSheet("color: red;")
            self.add_log("Отключено")
            self.clear_sensors_data()
            self.file_list_widget.clear()
            self.file_list.clear()
            self.ip_label.setText("IP адрес: --")
            self.ssid_label.setText("Текущий SSID: --")
            self.web_status_label.setText("STOPPED")
            self.web_status_label.setStyleSheet("color: red; font-weight: bold;")

    def send(self, cmd):
        if self.serial_thread:
            self.serial_thread.send_command(cmd)
            self.add_log(f">> {cmd}")

    # ----------------------- Запись данных (логирование) -----------------------
    def start_logging(self):
        interval = self.log_int_spin.value()
        duration = self.log_dur_spin.value()
        self.send(f"SET_LOG_INTERVAL:{interval}")
        self.send(f"SET_LOG_DURATION:{duration}")
        QTimer.singleShot(200, lambda: self.send("START_LOGGING"))

    # ----------------------- Обработка входящих данных -----------------------
    def handle_data(self, line):
        self.add_log(f"<< {line}")
        if line.startswith("DATA:"):
            # Ограничение частоты обновления карточек датчиков (250 мс)
            now = QDateTime.currentMSecsSinceEpoch()
            if now - self.last_sensor_update < 250:
                return
            self.last_sensor_update = now

            parts = line[5:].split(',')
            for i in range(8):
                if i*2 < len(parts):
                    t = parts[i*2]
                    h = parts[i*2+1] if i*2+1 < len(parts) else "---"
                    if t != "---" and h != "---":
                        try:
                            self.sensors_data[i] = [float(t), float(h)]
                            self.sensors_present[i] = True
                        except:
                            self.sensors_present[i] = False
                    else:
                        self.sensors_present[i] = False
            self.update_sensors()
        elif line.startswith("FILE:"):
            parts = line[5:].split(',')
            fname = parts[0]
            if fname not in self.file_list:
                self.file_list.append(fname)
                self.file_list_widget.addItem(fname)
        elif line == "END_OF_LIST":
            pass
        elif line.startswith("FILE_START:"):
            self.downloading_file = line[11:]
            self.log_file_content = []
        elif line == "FILE_END":
            if self.downloading_file and self.log_file_content:
                default_name = self.downloading_file.replace('/', '').replace('\\', '')
                path, _ = QFileDialog.getSaveFileName(self, "Сохранить файл", default_name, "*.txt")
                if path:
                    with open(path, 'w', encoding='utf-8') as f:
                        f.write('\n'.join(self.log_file_content))
                    QMessageBox.information(self, "Скачивание", f"Файл сохранён: {path}")
            self.downloading_file = None
            self.log_file_content = []
        elif line.startswith("LOGGING_STARTED"):
            self.show_notification("Запись данных", "Запись данных запущена")
            self.send("GET_LOG_REMAINING")
        elif line.startswith("LOGGING_STOPPED"):
            self.show_notification("Запись данных", "Запись данных завершена!")
            self.remaining_seconds = 0
            self.remaining_label.setText("Осталось: --")
            self.refresh_file_list()
        elif line.startswith("LOG_REMAINING:"):
            try:
                self.remaining_seconds = int(line[14:])
                self.update_remaining_display()
            except:
                pass
        elif line.startswith("IP_ADDRESS:"):
            ip = line[11:]
            self.ip_label.setText(f"IP адрес: {ip}")
        elif line.startswith("WEB_SERVER_STARTED:"):
            ip = line[19:]
            self.ip_label.setText(f"IP адрес: {ip}")
            self.web_status_label.setText("RUNNING")
            self.web_status_label.setStyleSheet("color: green; font-weight: bold;")
            self.show_notification("Веб-сервер", f"Запущен по адресу http://{ip}")
        elif line.startswith("WEB_SERVER_STOPPED"):
            self.web_status_label.setText("STOPPED")
            self.web_status_label.setStyleSheet("color: red; font-weight: bold;")
            self.show_notification("Веб-сервер", "Остановлен")
        elif line.startswith("SETTINGS:"):
            parts = line[9:].split(',')
            for p in parts:
                if '=' in p:
                    k, v = p.split('=')
                    if k == 'polling':
                        self.poll_spin.setValue(int(v)//1000)
                    elif k == 'log_interval':
                        self.log_int_spin.setValue(int(v)//1000)
                    elif k == 'log_duration':
                        self.log_dur_spin.setValue(int(v)//1000)
                    elif k == 'wifi_ssid':
                        if v == "none" or v == "":
                            self.ssid_label.setText("Текущий SSID: не задан")
                        else:
                            self.ssid_label.setText(f"Текущий SSID: {v}")
        elif line.startswith("SCAN_COMPLETE"):
            self.show_notification("Сканирование", "Сканирование завершено")
        elif line.startswith("CLEAR_COMPLETE"):
            self.show_notification("Очистка", "Все файлы удалены")
            self.refresh_file_list()
        elif line.startswith("ERROR:"):
            self.show_notification("Ошибка", line[6:])
        elif line.startswith("OK:"):
            pass
        else:
            if self.downloading_file is not None:
                self.log_file_content.append(line)

    def show_notification(self, title, message):
        """Неблокирующее уведомление (не вешает GUI)"""
        QTimer.singleShot(0, lambda: QMessageBox.information(self, title, message))

    def update_remaining_display(self):
        if self.remaining_seconds > 0:
            self.remaining_label.setText(f"Осталось: {self.remaining_seconds} сек")
            self.remaining_seconds -= 1
        else:
            self.remaining_label.setText("Осталось: 0 сек (запись остановлена)")

    # ----------------------- Обновление карточек датчиков -----------------------
    def update_sensors(self):
        for i in range(8):
            t_lbl, h_lbl, s_lbl = self.sensor_labels[i]
            if self.sensors_present[i]:
                temp, hum = self.sensors_data[i]
                t_lbl.setText(f"Темп: {temp:.1f} °C")
                h_lbl.setText(f"Влаж: {hum:.1f} %")
                s_lbl.setText("Статус: OK")
                s_lbl.setStyleSheet("color: green;")
            else:
                t_lbl.setText("Темп: ---")
                h_lbl.setText("Влаж: ---")
                s_lbl.setText("Статус: нет")
                s_lbl.setStyleSheet("color: red;")

    # ----------------------- Остальные служебные методы -----------------------
    def request_status(self):
        if self.serial_thread:
            self.send("GET_SETTINGS")
            self.send("GET_IP")

    def refresh_file_list(self):
        self.file_list_widget.clear()
        self.file_list.clear()
        self.send("LIST_FILES")

    def handle_error(self, err):
        self.add_log(f"Ошибка: {err}")
        self.toggle_connection()

    def on_poll_interval_changed(self, value):
        if self.serial_thread:
            self.send(f"SET_INTERVAL:{value*1000}")

    def on_log_interval_changed(self, value):
        if self.serial_thread:
            self.send(f"SET_LOG_INTERVAL:{value}")

    def on_log_duration_changed(self, value):
        if self.serial_thread:
            self.send(f"SET_LOG_DURATION:{value}")

    def set_wifi(self):
        ssid = self.wifi_ssid.text().strip()
        pwd = self.wifi_pass.text().strip()
        if ssid:
            self.send(f"SET_WIFI:{ssid},{pwd}")
            self.show_notification("WiFi", "Настройки отправлены, устройство перезагрузится. После перезагрузки нажмите 'Подключиться' заново.")
            QTimer.singleShot(3000, self.force_disconnect)
        else:
            self.show_notification("Ошибка", "SSID не может быть пустым")

    def clear_wifi(self):
        reply = QMessageBox.question(self, "Очистка WiFi",
                                     "Вы уверены, что хотите удалить сохранённые учётные данные WiFi?\nУстройство перезагрузится.",
                                     QMessageBox.Yes | QMessageBox.No, QMessageBox.No)
        if reply == QMessageBox.Yes:
            self.send("CLEAR_WIFI")
            QTimer.singleShot(2000, self.force_disconnect)

    def force_disconnect(self):
        if self.serial_thread:
            self.serial_thread.stop()
            self.serial_thread = None
            self.connect_btn.setText("Подключиться")
            self.status_label.setText("Не подключено (перезагрузка)")
            self.status_label.setStyleSheet("color: orange;")
            self.add_log("Устройство перезагружено, дождитесь и подключитесь заново.")

    def download_selected_file(self):
        item = self.file_list_widget.currentItem()
        if item:
            self.send(f"DOWNLOAD_FILE:{item.text()}")
        else:
            self.show_notification("Ошибка", "Выберите файл из списка")

    def closeEvent(self, event):
        if self.serial_thread:
            self.serial_thread.stop()
        event.accept()


if __name__ == "__main__":
    app = QApplication(sys.argv)
    window = RD25App()
    window.show()
    sys.exit(app.exec())