// 剪贴板记录类型
export interface ClipRecord {
    id: number;
    type: "text" | "image";
    preview: string;
    timestamp: string;
    isPinned: boolean;
}

// 设置类型
export interface Settings {
    retentionDays: number;
    maxRecords: number;
    autoStart: boolean;
    minimizeToTray: boolean;
}
