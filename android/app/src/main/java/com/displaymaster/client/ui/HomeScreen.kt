package com.displaymaster.client.ui

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.os.Build
import android.widget.Toast
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringArrayResource
import androidx.compose.ui.res.stringResource
import androidx.core.net.toUri
import com.displaymaster.client.R
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateContentSize
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowForward
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Computer
import androidx.compose.material.icons.rounded.Draw
import androidx.compose.material.icons.rounded.ErrorOutline
import androidx.compose.material.icons.rounded.ExpandLess
import androidx.compose.material.icons.rounded.ExpandMore
import androidx.compose.material.icons.rounded.Gesture
import androidx.compose.material.icons.rounded.Mouse
import androidx.compose.material.icons.rounded.OpenInFull
import androidx.compose.material.icons.automirrored.rounded.ScreenShare
import androidx.compose.material.icons.rounded.Keyboard
import androidx.compose.material.icons.rounded.Speed
import androidx.compose.material.icons.rounded.SystemUpdate
import androidx.compose.material.icons.rounded.TouchApp
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material.icons.rounded.Usb
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.ListItem
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.sp
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import com.displaymaster.client.AppUpdate
import com.displaymaster.client.DiscoveredPc
import com.displaymaster.client.DisplayMode
import com.displaymaster.client.DeviceInfo
import com.displaymaster.client.IssueReport
import com.displaymaster.client.NativeClient
import com.displaymaster.client.Phase
import com.displaymaster.client.Problem
import com.displaymaster.client.RecentHost
import com.displaymaster.client.Settings
import com.displaymaster.client.TouchMode
import com.displaymaster.client.UiState
import com.displaymaster.client.UpdateStep
import com.displaymaster.client.addressIn
import com.displaymaster.client.problemOf
import com.displaymaster.client.ui.theme.LocalStatusColors

@Composable
fun HomeScreen(
    state: UiState,
    settings: Settings,
    recents: List<RecentHost>,
    nearby: List<DiscoveredPc>,
    hasPen: Boolean,
    update: AppUpdate?,
    updateNeedsPermission: () -> Boolean,
    onUpdate: () -> Unit,
    onConnectUsb: () -> Unit,
    onConnectWifi: (String) -> Unit,
    onConnectNearby: (DiscoveredPc) -> Unit,
    onForget: (String) -> Unit,
    onCancel: () -> Unit,
    onConfirmPairing: (Boolean) -> Unit,
    onDismissError: () -> Unit,
    onRetry: (() -> Unit)?,
    onSettings: ((Settings) -> Settings) -> Unit,
) {
    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
            // Two panes on the Tab S7+ and the unfolded Fold 7; one pane on phones / cover screens.
            val wide = maxWidth >= 720.dp
            val scroll = rememberScrollState()
            Column(
                Modifier.fillMaxSize().verticalScroll(scroll).padding(horizontal = if (wide) 40.dp else 20.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                Column(Modifier.widthIn(max = 1120.dp).fillMaxWidth()) {
                    Spacer(Modifier.height(if (wide) 40.dp else 24.dp))
                    Header()
                    Spacer(Modifier.height(24.dp))
                    AnimatedVisibility(
                        visible = state.phase == Phase.Error,
                        enter = expandVertically() + fadeIn(),
                        exit = shrinkVertically() + fadeOut(),
                    ) {
                        ErrorBanner(state.message, state.usb, onDismissError, onRetry, Modifier.padding(bottom = 16.dp))
                    }
                    if (update != null) UpdateCard(update, updateNeedsPermission, onUpdate, Modifier.padding(bottom = 16.dp))
                    if (wide) {
                        Row(horizontalArrangement = Arrangement.spacedBy(20.dp)) {
                            Column(Modifier.weight(1.15f), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                                UsbCard(onConnectUsb)
                                WifiCard(nearby, recents, onConnectNearby, onConnectWifi, onForget)
                            }
                            Column(Modifier.weight(1f)) { SettingsCard(settings, hasPen, onSettings) }
                        }
                    } else {
                        Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                            UsbCard(onConnectUsb)
                            WifiCard(nearby, recents, onConnectNearby, onConnectWifi, onForget)
                            SettingsCard(settings, hasPen, onSettings)
                        }
                    }
                    Spacer(Modifier.height(32.dp))
                }
            }
        }
    }
    if (state.phase == Phase.Connecting) ConnectingDialog(state, onConfirmPairing, onCancel)
}

@Composable
private fun Header() {
    Row(verticalAlignment = Alignment.CenterVertically) {
        AppLogo(size = 48.dp)
        Spacer(Modifier.size(16.dp))
        Column {
            Text("DisplayMaster", style = MaterialTheme.typography.headlineMedium)
            Text(
                stringResource(R.string.tagline),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun UsbCard(onConnect: () -> Unit) {
    Surface(
        shape = MaterialTheme.shapes.large,
        color = MaterialTheme.colorScheme.primaryContainer,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(Modifier.padding(20.dp), verticalAlignment = Alignment.CenterVertically) {
            PulsingIcon(Icons.Rounded.Usb, MaterialTheme.colorScheme.onPrimaryContainer, size = 52.dp)
            Spacer(Modifier.size(12.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text("USB", style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.onPrimaryContainer)
                Text(
                    stringResource(R.string.usb_hint),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.8f),
                )
                Spacer(Modifier.height(8.dp))
                Button(onClick = onConnect) {
                    Text(stringResource(R.string.usb_connect))
                    Spacer(Modifier.size(8.dp))
                    Icon(Icons.AutoMirrored.Rounded.ArrowForward, null, Modifier.size(18.dp))
                }
            }
        }
    }
}

@Composable
private fun WifiCard(
    nearby: List<DiscoveredPc>,
    recents: List<RecentHost>,
    onConnectNearby: (DiscoveredPc) -> Unit,
    onConnect: (String) -> Unit,
    onForget: (String) -> Unit,
) {
    var address by rememberSaveable { mutableStateOf("") }
    val valid = address.isNotBlank()
    SectionCard(title = stringResource(R.string.wifi_title), icon = Icons.Rounded.Wifi) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(
                value = address,
                onValueChange = { address = it.trim() },
                label = { Text(stringResource(R.string.pc_address)) },
                placeholder = { Text("192.168.1.20") },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Go),
                keyboardActions = KeyboardActions(onGo = { if (valid) onConnect(address) }),
                modifier = Modifier.weight(1f),
            )
            Spacer(Modifier.size(12.dp))
            FilledTonalButton(onClick = { onConnect(address) }, enabled = valid, modifier = Modifier.height(56.dp)) {
                Text(stringResource(R.string.connect))
            }
        }
        if (nearby.isNotEmpty()) {
            Text(stringResource(R.string.on_this_network), style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Column {
                nearby.forEachIndexed { i, pc ->
                    if (i > 0) HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                    ListItem(
                        headlineContent = { Text(pc.name) },
                        supportingContent = { Text(pc.address) },
                        leadingContent = { Icon(Icons.Rounded.Computer, null, tint = LocalStatusColors.current.connected) },
                        trailingContent = { Icon(Icons.AutoMirrored.Rounded.ArrowForward, stringResource(R.string.connect)) },
                        colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainer),
                        modifier = Modifier.fillMaxWidth().clickable { onConnectNearby(pc) },
                    )
                }
            }
        }
        if (recents.isNotEmpty()) {
            Text(stringResource(R.string.recent), style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Column {
                recents.forEachIndexed { i, host ->
                    if (i > 0) HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                    ListItem(
                        headlineContent = { Text(host.name.ifBlank { host.address }) },
                        supportingContent = { Text(host.address) },
                        leadingContent = { Icon(Icons.Rounded.Computer, null) },
                        trailingContent = {
                            IconButton(onClick = { onForget(host.address) }) {
                                Icon(Icons.Rounded.Close, stringResource(R.string.forget_host, host.name))
                            }
                        },
                        colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainer),
                        modifier = Modifier.fillMaxWidth().clickable { onConnect(host.address) },
                    )
                }
            }
        } else if (nearby.isEmpty()) {
            Text(
                stringResource(R.string.wifi_hint),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun SwitchRow(
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    title: String,
    subtitle: String,
    checked: Boolean,
    onChange: (Boolean) -> Unit,
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(icon, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
        Spacer(Modifier.size(12.dp))
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge)
            Text(subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked = checked, onCheckedChange = onChange)
    }
}

@Composable
private fun SettingsCard(settings: Settings, hasPen: Boolean, onSettings: ((Settings) -> Settings) -> Unit) {
    SectionCard(title = stringResource(R.string.preferences), icon = Icons.Rounded.Tune) {
        ChoiceRow(
            label = stringResource(R.string.display),
            options = listOf(DisplayMode.Extend to stringResource(R.string.mode_extend), DisplayMode.Mirror to stringResource(R.string.mode_mirror)),
            selected = if (settings.displayMode == DisplayMode.Tablet) DisplayMode.Mirror else settings.displayMode,
            onSelect = { m -> onSettings { it.copy(displayMode = m) } },
            icons = listOf(Icons.Rounded.OpenInFull, Icons.AutoMirrored.Rounded.ScreenShare),
        )
        ChoiceRow(
            label = stringResource(R.string.finger_input),
            options = listOf(TouchMode.Touch to stringResource(R.string.input_touch), TouchMode.Mouse to stringResource(R.string.input_mouse), TouchMode.Trackpad to stringResource(R.string.input_trackpad)),
            selected = settings.touchMode,
            onSelect = { m -> onSettings { it.copy(touchMode = m) } },
            icons = listOf(Icons.Rounded.TouchApp, Icons.Rounded.Mouse, Icons.Rounded.Gesture),
        )
        ChoiceRow(
            label = stringResource(R.string.frame_rate),
            options = listOf(60 to "60 Hz", 90 to "90 Hz", 120 to "120 Hz"),
            selected = settings.maxFps,
            onSelect = { f -> onSettings { it.copy(maxFps = f) } },
        )
        SwitchRow(
            icon = Icons.Rounded.Speed,
            title = stringResource(R.string.overlay_title),
            subtitle = stringResource(R.string.overlay_subtitle),
            checked = settings.showStats,
            onChange = { v -> onSettings { it.copy(showStats = v) } },
        )
        SwitchRow(
            icon = Icons.Rounded.Gesture,
            title = stringResource(R.string.gestures_title),
            subtitle = stringResource(R.string.gestures_subtitle),
            checked = settings.touchGestures,
            onChange = { v -> onSettings { it.copy(touchGestures = v) } },
        )
        SwitchRow(
            icon = Icons.Rounded.Wifi,
            title = stringResource(R.string.autoconnect_title),
            subtitle = stringResource(R.string.autoconnect_subtitle),
            checked = settings.autoConnect,
            onChange = { v -> onSettings { it.copy(autoConnect = v) } },
        )
        SwitchRow(
            icon = Icons.Rounded.Keyboard,
            title = stringResource(R.string.shortcuts_title),
            subtitle = stringResource(R.string.shortcuts_subtitle),
            checked = settings.showShortcuts,
            onChange = { v -> onSettings { it.copy(showShortcuts = v) } },
        )
        if (hasPen) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Rounded.Draw, null, tint = LocalStatusColors.current.pen)
                Spacer(Modifier.size(12.dp))
                Text(
                    stringResource(R.string.pen_detected),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

/** What went wrong in one sentence; unfolds to steps to try and a filled-in bug report. */
@Composable
private fun ErrorBanner(message: String, usb: Boolean, onDismiss: () -> Unit, onRetry: (() -> Unit)?, modifier: Modifier = Modifier) {
    val problem = problemOf(message, usb)
    var open by rememberSaveable(message) { mutableStateOf(false) }
    val color = MaterialTheme.colorScheme.onErrorContainer
    Surface(color = MaterialTheme.colorScheme.errorContainer, shape = MaterialTheme.shapes.medium, modifier = modifier.fillMaxWidth()) {
        Column(Modifier.padding(start = 16.dp, top = 4.dp, bottom = 8.dp, end = 4.dp).animateContentSize()) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Rounded.ErrorOutline, null, tint = color)
                Spacer(Modifier.size(12.dp))
                Text(
                    if (problem == Problem.Unknown) message else stringResource(problem.text, addressIn(message)),
                    color = color,
                    style = MaterialTheme.typography.bodyLarge,
                    modifier = Modifier.weight(1f).padding(vertical = 8.dp),
                )
                IconButton(onClick = onDismiss) { Icon(Icons.Rounded.Close, stringResource(R.string.dismiss), tint = color) }
            }
            FlowRow(
                Modifier.padding(start = 36.dp, end = 12.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                itemVerticalAlignment = Alignment.CenterVertically,
            ) {
                if (onRetry != null) {
                    Button(
                        onClick = onRetry,
                        colors = ButtonDefaults.buttonColors(containerColor = color, contentColor = MaterialTheme.colorScheme.errorContainer),
                    ) { Text(stringResource(R.string.retry)) }
                }
                if (problem.tips != 0) {
                    TextButton(onClick = { open = !open }) {
                        Text(stringResource(R.string.help_title), color = color)
                        Icon(if (open) Icons.Rounded.ExpandLess else Icons.Rounded.ExpandMore, null, tint = color)
                    }
                }
            }
            if (open && problem.tips != 0) ErrorHelp(problem.tips, message, usb, Modifier.padding(start = 36.dp, top = 4.dp, end = 12.dp, bottom = 8.dp))
        }
    }
}

/** A newer version of this app from the PC: one button, and what's going on. */
@Composable
private fun UpdateCard(update: AppUpdate, needsPermission: () -> Boolean, onUpdate: () -> Unit, modifier: Modifier = Modifier) {
    val failed = update.step == UpdateStep.Failed
    var hidden by rememberSaveable(update.version, failed) { mutableStateOf(false) }
    var open by rememberSaveable(update.version, failed) { mutableStateOf(false) }
    if (hidden) return
    val busy = update.step == UpdateStep.Downloading || update.step == UpdateStep.Installing
    val background = if (failed) MaterialTheme.colorScheme.errorContainer else MaterialTheme.colorScheme.secondaryContainer
    val color = if (failed) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onSecondaryContainer
    Surface(color = background, shape = MaterialTheme.shapes.medium, modifier = modifier.fillMaxWidth()) {
        Column(Modifier.padding(start = 16.dp, top = 12.dp, bottom = 8.dp, end = 16.dp).animateContentSize()) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(if (failed) Icons.Rounded.ErrorOutline else Icons.Rounded.SystemUpdate, null, tint = color)
                Spacer(Modifier.size(12.dp))
                Text(
                    when (update.step) {
                        UpdateStep.Downloading -> stringResource(R.string.update_downloading, update.version)
                        UpdateStep.Installing -> stringResource(R.string.update_installing, update.version)
                        UpdateStep.Failed -> stringResource(update.problem.text)
                        else -> stringResource(R.string.update_available, update.version)
                    },
                    color = color,
                    style = MaterialTheme.typography.bodyLarge,
                )
            }
            Column(Modifier.padding(start = 36.dp, top = 4.dp)) {
                if (update.step == UpdateStep.Downloading) {
                    LinearProgressIndicator(progress = { update.progress }, modifier = Modifier.fillMaxWidth().padding(vertical = 8.dp))
                } else if (!failed) {
                    Text(
                        stringResource(if (!busy && needsPermission()) R.string.update_allow else R.string.update_closes),
                        color = color,
                        style = MaterialTheme.typography.bodyMedium,
                    )
                }
                if (!busy) {
                    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), itemVerticalAlignment = Alignment.CenterVertically) {
                        Button(
                            onClick = onUpdate,
                            colors = if (failed) ButtonDefaults.buttonColors(containerColor = color, contentColor = background) else ButtonDefaults.buttonColors(),
                        ) { Text(stringResource(if (failed) R.string.retry else R.string.update_button)) }
                        if (failed) {
                            TextButton(onClick = { open = !open }) {
                                Text(stringResource(R.string.help_title), color = color)
                                Icon(if (open) Icons.Rounded.ExpandLess else Icons.Rounded.ExpandMore, null, tint = color)
                            }
                        }
                        TextButton(onClick = { hidden = true }) { Text(stringResource(R.string.update_later), color = color) }
                    }
                }
                if (failed && open) {
                    ErrorHelp(update.problem.tips, "Update to ${update.version} failed: ${update.message}", usb = false, Modifier.padding(top = 4.dp, bottom = 8.dp))
                }
            }
        }
    }
}

@Composable
private fun ErrorHelp(tips: Int, message: String, usb: Boolean, modifier: Modifier) {
    val color = MaterialTheme.colorScheme.onErrorContainer
    val context = LocalContext.current
    Column(modifier, verticalArrangement = Arrangement.spacedBy(8.dp)) {
        stringArrayResource(tips).forEachIndexed { i, tip ->
            Row {
                Text("${i + 1}.", Modifier.widthIn(min = 24.dp), color = color, style = MaterialTheme.typography.bodyMedium)
                Text(tip, color = color, style = MaterialTheme.typography.bodyMedium)
            }
        }
        HorizontalDivider(Modifier.padding(vertical = 4.dp), color = color.copy(alpha = 0.3f))
        Text(stringResource(R.string.report_title), color = color, style = MaterialTheme.typography.titleSmall)
        Text(stringResource(R.string.report_hint), color = color, style = MaterialTheme.typography.bodySmall)
        OutlinedButton(onClick = { openReport(context, message, usb) }, border = BorderStroke(1.dp, color)) {
            Text(stringResource(R.string.report_button), color = color)
        }
    }
}

private fun openReport(context: Context, message: String, usb: Boolean) {
    val version = DeviceInfo.appVersion(context)
    val device = "${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE}"
    try {
        context.startActivity(Intent(Intent.ACTION_VIEW, IssueReport.url(message, usb, version, device, NativeClient.nativeRecentLog()).toUri()))
    } catch (_: ActivityNotFoundException) {
        Toast.makeText(context, context.getString(R.string.report_no_browser, IssueReport.ISSUES.removePrefix("https://")), Toast.LENGTH_LONG).show()
    }
}

@Composable
private fun ConnectingDialog(state: UiState, onConfirmPairing: (Boolean) -> Unit, onCancel: () -> Unit) {
    val code = state.pairingCode
    Dialog(onDismissRequest = onCancel) {
        Surface(shape = MaterialTheme.shapes.extraLarge, color = MaterialTheme.colorScheme.surfaceContainerHigh) {
            Column(
                Modifier.padding(horizontal = 32.dp, vertical = 28.dp).widthIn(min = 240.dp, max = 360.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(16.dp),
            ) {
                if (state.confirmOnDevice) {
                    Icon(Icons.Rounded.Lock, null, Modifier.size(40.dp), tint = MaterialTheme.colorScheme.primary)
                } else {
                    Box(contentAlignment = Alignment.Center) {
                        CircularProgressIndicator(Modifier.size(56.dp), strokeWidth = 4.dp)
                        AppLogo(size = 26.dp)
                    }
                }
                Text(
                    when {
                        state.confirmOnDevice -> stringResource(R.string.pair_title)
                        state.awaitingApproval -> stringResource(R.string.confirm_title)
                        state.reconnecting > 0 -> stringResource(R.string.reconnecting_title)
                        else -> stringResource(R.string.connecting_title)
                    },
                    style = MaterialTheme.typography.titleLarge,
                )
                Text(
                    when {
                        state.confirmOnDevice -> stringResource(R.string.pair_text)
                        state.awaitingApproval && code.isNotEmpty() -> stringResource(R.string.confirm_code)
                        state.awaitingApproval -> stringResource(R.string.confirm_first_time)
                        state.reconnecting > 0 ->
                            stringResource(R.string.reconnecting_text, state.hostName.ifBlank { stringResource(R.string.your_pc) }, state.reconnecting)
                        state.target == "USB" -> stringResource(R.string.reaching_usb)
                        else -> stringResource(R.string.reaching, state.target)
                    },
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                )
                if (code.isNotEmpty() && (state.confirmOnDevice || state.awaitingApproval)) {
                    Text(
                        code,
                        style = MaterialTheme.typography.displaySmall,
                        fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.SemiBold,
                        letterSpacing = 4.sp,
                    )
                }
                if (state.confirmOnDevice) {
                    Button(onClick = { onConfirmPairing(true) }, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.codes_match)) }
                    TextButton(onClick = { onConfirmPairing(false) }) { Text(stringResource(R.string.codes_differ)) }
                } else {
                    TextButton(onClick = onCancel, colors = ButtonDefaults.textButtonColors()) { Text(stringResource(R.string.cancel)) }
                }
            }
        }
    }
}
