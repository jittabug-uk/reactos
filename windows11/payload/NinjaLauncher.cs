using System;
using System.Diagnostics;
using System.Drawing;
using System.Windows.Forms;

namespace NinjaOS {
    internal sealed class Launcher : Form {
        [STAThread]
        static void Main() {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new Launcher());
        }
        Launcher() {
            Text = "Ninja-OS Launcher";
            ClientSize = new Size(560, 390);
            MinimumSize = new Size(480, 360);
            BackColor = Color.FromArgb(15, 22, 35);
            ForeColor = Color.White;
            Font = new Font("Segoe UI", 11);
            StartPosition = FormStartPosition.CenterScreen;
            var grid = new TableLayoutPanel { Dock = DockStyle.Fill, Padding = new Padding(24), ColumnCount = 2, RowCount = 5 };
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50));
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50));
            grid.RowStyles.Add(new RowStyle(SizeType.Absolute, 64));
            for (int i = 0; i < 3; i++) grid.RowStyles.Add(new RowStyle(SizeType.Percent, 33.333f));
            grid.RowStyles.Add(new RowStyle(SizeType.Absolute, 36));
            var heading = new Label { Text = "NINJA-OS", Font = new Font("Segoe UI", 24, FontStyle.Bold), Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft };
            grid.Controls.Add(heading, 0, 0); grid.SetColumnSpan(heading, 2);
            Add(grid, "Installed apps", 0, 1, delegate { Run("explorer.exe", "shell:AppsFolder"); });
            Add(grid, "File Explorer", 1, 1, delegate { Run("explorer.exe", ""); });
            Add(grid, "Settings", 0, 2, delegate { Run("ms-settings:", ""); });
            Add(grid, "Device Manager", 1, 2, delegate { Run("devmgmt.msc", ""); });
            Add(grid, "Control Panel", 0, 3, delegate { Run("control.exe", ""); });
            Add(grid, "Open an application", 1, 3, delegate {
                using(var dialog = new OpenFileDialog { Filter = "Programs (*.exe)|*.exe", CheckFileExists = true }) {
                    if (dialog.ShowDialog(this) == DialogResult.OK) Run(dialog.FileName, "");
                }
            });
            var footer = new Label { Text = "Windows 11 system services and desktop remain active.", Dock = DockStyle.Fill, ForeColor = Color.LightSteelBlue, TextAlign = ContentAlignment.MiddleLeft, AutoEllipsis = true };
            grid.Controls.Add(footer, 0, 4); grid.SetColumnSpan(footer, 2);
            Controls.Add(grid);
        }
        void Add(TableLayoutPanel grid, string name, int col, int row, Action action) {
            var b = new Button { Text = name, Dock = DockStyle.Fill, Margin = new Padding(4), FlatStyle = FlatStyle.Flat, BackColor = Color.FromArgb(35, 54, 77), ForeColor = Color.White };
            b.FlatAppearance.BorderColor = Color.FromArgb(75, 106, 145);
            b.Click += delegate { action(); }; grid.Controls.Add(b, col, row);
        }
        void Run(string file, string args) {
            try { Process.Start(new ProcessStartInfo(file, args) { UseShellExecute = true }); }
            catch (Exception ex) { MessageBox.Show(this, ex.Message, "Unable to open", MessageBoxButtons.OK, MessageBoxIcon.Warning); }
        }
    }
}
