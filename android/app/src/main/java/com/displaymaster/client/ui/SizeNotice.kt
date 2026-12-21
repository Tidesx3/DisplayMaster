package com.displaymaster.client.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.displaymaster.client.R
import com.displaymaster.client.VideoConfig

/**
 * Says why the picture is softer than the screen: this device's decoder can't play its full size,
 * so the PC sends a smaller one. Stays until closed (the X or a tap on it). Once closed, it doesn't
 * come back for the same sizes ([VideoConfig.sizeNoticeKey]).
 */
@Composable
fun SizeNotice(video: VideoConfig, closed: Set<String>, onClose: (String) -> Unit, modifier: Modifier = Modifier) {
    val visible = video.smallerForDecoder && video.sizeNoticeKey !in closed
    var shown by remember { mutableStateOf(video) }  // keeps the text during the exit animation
    LaunchedEffect(video, visible) { if (visible) shown = video }
    AnimatedVisibility(
        visible = visible,
        enter = fadeIn() + slideInVertically { -it },
        exit = fadeOut() + slideOutVertically { -it },
        modifier = modifier,
    ) {
        val v = shown
        Surface(
            onClick = { onClose(v.sizeNoticeKey) },
            color = MaterialTheme.colorScheme.inverseSurface,
            contentColor = MaterialTheme.colorScheme.inverseOnSurface,
            shape = RoundedCornerShape(24.dp),
            shadowElevation = 6.dp,
            modifier = Modifier.widthIn(max = 560.dp),
        ) {
            Row(
                Modifier.padding(start = 18.dp, end = 4.dp, top = 4.dp, bottom = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Icon(Icons.Rounded.Info, null, Modifier.size(18.dp))
                Text(
                    stringResource(R.string.size_notice, "${v.width} × ${v.height}", "${v.fullWidth} × ${v.fullHeight}"),
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.weight(1f, fill = false).padding(vertical = 8.dp),
                )
                IconButton(onClick = { onClose(v.sizeNoticeKey) }) {
                    Icon(Icons.Rounded.Close, contentDescription = stringResource(R.string.dismiss), Modifier.size(20.dp))
                }
            }
        }
    }
}
