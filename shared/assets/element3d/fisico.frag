#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp sampler2DArray;
precision highp samplerCube;



struct RenderState
{
	int dynamicReflection;
	bool clipPlane;
	bool globalEnvironment;
	bool ambientOcclusion;
	bool rayTracedShadows, shadowMaps;
	bool blendOpacity;
	bool globalWireframe;
	bool wireframeSupersample;
	bool flipNormals;
	bool pad0, pad1;
};

layout(std140) uniform ShaderState
{
	RenderState renderState;

	vec2 frameBufferSize;

	int objectId;

	vec2 modelUvOffset;
	vec4 modelColor;

	mat4 modelMatrix;
	mat4 baseModelMatrix;
	mat4 normalMatrix;

	mat4 dynamicPlaneMatrix;
	mat4 cubeViewMatrix[6];

	vec4 clipPlane;
};

layout(std140) uniform TransformMatrices
{
	mat4 viewMatrix, projectionMatrix;
	vec3 eyePosition;
	vec2 viewportScale, viewportOffset;
};

struct DynamicReflection
{
	int clipMirror;
	bool disableEnvironment;
	vec4 offset, reflectDirection;
};

layout(std140) uniform ModelProperties
{
	vec4 modelFlip;
	vec2 uvRepeat, uvOffset;
	float normalInvert, flipNormal;

	DynamicReflection dynamicReflection;
} modelProperties;




struct Channel
{
	float gamma, amount, contrast, saturation, brightness, invert;
	bool unmultiply, pad1;
	vec2 uvRepeat, uvOffset;
	vec2 levelInput, levelOutput;
};

struct Normal
{
	bool simple, swapXY;
	vec2 invert;
};

struct SubSurfaceMaterial
{
	bool enabled;
	float intensity, diffusion, absorption, absorptionExponent, penetrationExponent, pad0, pad1;
	vec4 color;
};

struct WireframeMaterial
{
	bool enabled;			// todo: replace with shader permuts later
	float lineWidth;
	int drawMode;			// 0 = over, 1 = lines (discard other)
	int colorMode;			// 0 = use color, 1 = use material
	int transferMode;		// 0 = mix, 1 = screen, 2 = add, 3 = multiply
	bool hasFogInfluence;	// will consider fog if set to true	
	float fresnel, bias;	// fresnel term (intensity and exponent)
	vec4 color;
};

layout(std140) uniform MaterialProperties
{
	vec4 diffuseColor, specularColor, emissiveColor, reflectColor, refractColor;
	float diffuseAmount, ambientAmount, specularAmount, emissiveAmount;
	float specularShininess, specularSize, flatShading, environmentMultiplier;
	float opacity, matteShadow, matteReflection, matteUseDiffuseAlpha, twoSided;

	float reflectAmount, refractAmount;
	float refractDistortion, reflectSpecularInfluence, refractSpecularInfluence;
	float reflectFresnel, refractFresnel, reflectBias, refractBias;
	int reflectMode, refractMode;
	float emissiveFresnel, emissiveBias, emissiveDiffuse;

	float ambientOcclusionAmount, glowAmount, environmentDirection;
	float alphaThreshold;

	bool receiveShadow, ignoreIbl, energyConservation, pad0, pad1;

	SubSurfaceMaterial subSurface;

	Normal normal;

	WireframeMaterial wireframe;

	Channel diffuseChannel, specularChannel, occlusionChannel, emissiveChannel, normalChannel, environmentChannel, reflectChannel;
} material;

struct Fog
{
	vec4 color;
	float start, invDistance, falloff, pad0;
};

struct Shadow
{
	bool enabled, rayTraced;
	float penumbraDepth, softSamples, softRadius, jitter;
	float reflectionInfluence, gamma, bias;
	bool smoothSample;
	vec2 invMapSize;
	float softBlurDepthBias;
};

struct SubSurface
{
	bool enabled;
	float intensity, samples, diffusion, tintFactor, jitter, absorptionMultiplier, falloffMultiplier, lightBlending, sssBias;
};

struct AmbientOcclusion
{
	bool enabled;
	float emissiveInfluence, lightInfluence, fogInfluence, colorMode, contrast, pad0, pad1;
	vec4 color;
};

struct MatteShadow
{
	float opacity;
	float lightInfluence;
	vec4 shadowTint;
};

struct Mixer
{
	float ambient, diffuse, specular, reflect, refract, emissive, subSurface, shadows;
};

struct OutputProperties
{
	float depthMin, depthInvRange, depthClamp;

	mat4 dofViewMatrix, dofProjectionMatrix;
	float dofSpacing;
	
	float wireframeOnly;

	float specularCompression;
};

layout(std140) uniform RenderProperties
{
	Fog fog;
	Shadow shadow;
	SubSurface subSurface;
	AmbientOcclusion ao;
	MatteShadow matteShadow;
	Mixer mixer;

	OutputProperties outputProperties;

	Channel environmentChannel;

	mat4 environmentMatrix;
	vec4 environmentTint;
	float environmentExposure, environmentGamma;
	float gamma;

	float globalWireframeWidth;
	float lineWidthMultiplicator;	
} render;

struct Light
{
	vec4 position, direction, diffuse;
	float cosCone, feather, falloff;
	int type;
	
	// shadow
	int shadowId;
	float diffusion, darkness, shadowBias;
	mat4 shadowMatrix;
	mat4 projectionMatrix;
};

layout(std140) uniform Lights
{
	int numLights, pad0, pad1, pad2;
	
	Light lights[8];
	
	vec4 ambientLights;
};

in vec4 base_worldPosition;
in vec3 base_worldNormal;
in vec3 base_objNormal;
in vec4 base_worldTangent;
in vec4 base_viewPosition;
in vec2 base_texCoords;
in float base_worldScale;

const float PI = 3.14159265;
const float PI2 = 6.28318531;

float safe_pow(float b, float e)
{
	return (b <= 0.0) ? 0.0 : pow(max(b, 1e-6), e);
}

vec3 safe_pow3(vec3 b, vec3 e)
{
	return mix(vec3(0.0), pow(max(b, vec3(1e-6)), e), greaterThan(b, vec3(0.0)));
}



float fresnel(float incident, float fresnel, float bias)
{
	float resFresnel = 1.0;
	
	if (bias >= 0.01)
	{
		float inc = (fresnel > 0.0) ? 1.0 - incident : incident;
		
		float absFresnel = abs(fresnel);
		resFresnel = safe_pow(inc, bias) * absFresnel + (1.0 - absFresnel);
	}
	
	return resFresnel;
}

vec4 contrast_saturation(vec4 color, float gamma, float contrast, float saturation, float brightness, vec2 levelInput, vec2 levelOutput)
{
	if (contrast > 0.0)
	{
		float halfWay = (contrast - 1.0) * 0.5;
		color.rgb = min(max(color.rgb, vec3(1.0)), max(vec3(0.0), color.rgb * contrast - halfWay));
	}
	else
		color.rgb = color.rgb * (contrast + 1.0) - contrast * 0.5;

	float lum = (max(max(color.r, color.g), color.b) + min(min(color.r, color.g), color.b)) * 0.5;
	color.rgb = max(vec3(0.0), color.rgb * saturation + lum * (1.0 - saturation));

	color.rgb *= brightness;

	color.rgb = (color.rgb - vec3(levelInput.x)) / vec3(max(0.01, levelInput.y - levelInput.x));
	color.rgb = max(vec3(0.0), vec3(levelOutput.x) + color.rgb * (levelOutput.y - levelOutput.x));

	color.rgb = safe_pow3(color.rgb, vec3(gamma));

	return color;
}

vec4 sample_texture_channel(sampler2D textureSampler, const Channel channel, vec4 defaultColor)
{
	vec2 transformedCoords = base_texCoords * channel.uvRepeat + channel.uvOffset + modelUvOffset;

	vec4 textureColor = texture(textureSampler, transformedCoords);

	textureColor = contrast_saturation(textureColor, channel.gamma, channel.contrast, channel.saturation, channel.brightness, channel.levelInput, channel.levelOutput);

	textureColor.rgb = mix(textureColor.rgb, max(vec3(0.0), vec3(1.0) - textureColor.rgb), channel.invert);

	return textureColor * channel.amount + (1.0 - channel.amount) * defaultColor;
}



float process_wireframe_fragments()
{
	return 0.0;
}

vec4 apply_wireframe_rendering(vec4 color, float fogOpacity, float incident)
{
	return vec4(color.rgb * (1.0 - render.outputProperties.wireframeOnly), color.a);
}


vec4 sample_texture_channel(sampler2D textureSampler, const Channel channel, vec4 defaultColor);

uniform sampler2D diffuseSampler;

vec4 get_diffuse_texture_color()
{
	vec4 diffuseTexture =  sample_texture_channel(diffuseSampler, material.diffuseChannel, vec4(1.0));
	
	if (diffuseTexture.a < material.alphaThreshold)
		discard;

	return diffuseTexture;
}


vec4 sample_texture_channel(sampler2D textureSampler, const Channel channel, vec4 defaultColor);

uniform sampler2D specularSampler;

vec4 get_specular_texture_color()
{
	return sample_texture_channel(specularSampler, material.specularChannel, vec4(1.0));
}


float fresnel(float incident, float fresnel, float bias);

vec4 sample_texture_channel(sampler2D textureSampler, const Channel channel, vec4 defaultColor);

uniform sampler2D emissiveSampler;

vec4 get_emissive_texture_color()
{
	return sample_texture_channel(emissiveSampler, material.emissiveChannel, vec4(1.0));
}

vec4 get_emissive_color(float incident, vec4 diffuse)
{
	vec4 emissiveTexture = get_emissive_texture_color();

	vec4 emissive = emissiveTexture * material.emissiveColor * material.emissiveAmount;
	emissive *= fresnel(incident, material.emissiveFresnel, material.emissiveBias);
	emissive *= render.mixer.emissive;

	return emissive * (diffuse * material.emissiveDiffuse + (1.0 - material.emissiveDiffuse));
}



vec4 sample_texture_channel(sampler2D textureSampler, const Channel channel, vec4 defaultColor);

uniform sampler2D reflectSampler;

vec4 get_reflect_texture_color()
{
	return sample_texture_channel(reflectSampler, material.reflectChannel, vec4(1.0));
}


uniform sampler2D normalSampler;

vec3 get_normal_texture()
{
	vec2 transformedCoords = base_texCoords * material.normalChannel.uvRepeat + material.normalChannel.uvOffset + modelUvOffset;

	vec4 normalTexture = texture(normalSampler, transformedCoords);

	vec3 normal = (material.normal.simple ? normalTexture.xyz : normalTexture.wyz) * 2.0 - vec3(1.0);
	normal.xy *= material.normalChannel.amount;

	normal.z = sqrt(max(0.00001, 1.0 - dot(normal.xy, normal.xy)));

	if (material.normal.swapXY)
		normal.xy = normal.yx;

	normal.xy *= material.normal.invert;

	return normalize(normal);
}

mat3 get_tbn_matrix(vec3 normal)
{
	vec3 tangent = normalize(base_worldTangent.xyz);
	vec3 bitangent = normalize(cross(normal, tangent) * base_worldTangent.w);
	
	return mat3(tangent, bitangent, normal);
}

vec3 get_normal()
{
	vec3 normal = normalize(base_worldNormal * modelProperties.flipNormal);

	if (material.flatShading > 0.0)
	{
		vec3 posDx = dFdx(base_worldPosition.xyz);
		vec3 posDy = dFdy(base_worldPosition.xyz);
		
		vec3 n = -cross(posDx, posDy);
		float l = length(n);
		if (l > 0.0)
		{
			n *= 1.0 / l;
			normal = normalize(n * material.flatShading + normal * (1.0 - material.flatShading));
		}
	}

	float frontFace = (gl_FrontFacing ? 1.0 : -1.0f) * modelProperties.normalInvert;
	return normalize(get_tbn_matrix(normal) * get_normal_texture()) * mix(1.0, frontFace, material.twoSided);
}



float fresnel(float incident, float fresnel, float bias);
vec4 get_reflect_texture_color();

uniform sampler2D environmentSampler;
uniform sampler2D dynamicReflectSampler;
uniform samplerCube dynamicReflectCubeSampler;

vec4 blend_reflect(const vec4 baseReflection, const vec4 dynamicReflection)
{
	return baseReflection * (1.0 - dynamicReflection.a) + dynamicReflection;
}

vec4 get_dynamic_plane_color(vec3 direction, bool refract)
{
	vec4 dynamicReflection = vec4(0.0);

	if (renderState.dynamicReflection == 0)
		return dynamicReflection;

	if (renderState.dynamicReflection == 1 && !refract)
	{
		if (modelProperties.dynamicReflection.clipMirror != 0)
		{
			float relativePosition = dot((base_worldPosition - baseModelMatrix * modelProperties.dynamicReflection.offset).xyz, mat3(baseModelMatrix) * modelProperties.dynamicReflection.reflectDirection.xyz);

			if ((relativePosition < 0.0 && modelProperties.dynamicReflection.clipMirror == 1) ||
				(relativePosition > 0.0 && modelProperties.dynamicReflection.clipMirror == 2))
				return dynamicReflection;
		}

		vec3 normal = get_normal_texture();

		vec4 planeReflectionPosition = dynamicPlaneMatrix * base_worldPosition;
		planeReflectionPosition.xy = 0.5 * planeReflectionPosition.xy + 0.5 * planeReflectionPosition.w + normal.xy * base_worldScale * 0.25;

		dynamicReflection = textureProj(dynamicReflectSampler, planeReflectionPosition);
	}
	else if (renderState.dynamicReflection == 2)
	{
		direction.y = -direction.y;
		dynamicReflection = texture(dynamicReflectCubeSampler, direction);
	}

	return dynamicReflection;
}

vec4 get_environment_texture_color(const vec3 direction)
{
	Channel textureChannel = material.environmentChannel;
	if (renderState.globalEnvironment) textureChannel = render.environmentChannel;

	ivec2 texSize = textureSize(environmentSampler, 0);

	float latitude = atan(direction.x, direction.z) / PI2 + 0.5;
	float longitude = atan(direction.y, sqrt(direction.x*direction.x + direction.z*direction.z)) / PI * (1.0 - 1.0 / float(texSize.y)) + 0.5;

	vec2 coords = vec2(latitude, longitude);

	vec2 dddx, dddy;
	dddx.x = dFdx(direction.x);
	dddx.y = dFdx(direction.y);
	dddy.x = dFdy(direction.x);
	dddy.y = dFdy(direction.y);

 	vec2 coordDx = vec2(length(dddx) / PI2, dFdx(longitude));
	vec2 coordDy = vec2(length(dddy) / PI2, dFdy(longitude));
 
	vec2 transformedUV = coords * textureChannel.uvRepeat + textureChannel.uvOffset;

	vec4 environment = textureGrad(environmentSampler, transformedUV, coordDx, coordDy);

	environment.rgb = mix(environment.rgb, max(vec3(0.0), vec3(1.0) - environment.rgb), textureChannel.invert);

	environment.a *= textureChannel.amount;

	environment = contrast_saturation(environment, textureChannel.gamma * render.environmentGamma, textureChannel.contrast, textureChannel.saturation, textureChannel.brightness * render.environmentExposure, textureChannel.levelInput, textureChannel.levelOutput);

	return environment * render.environmentTint;
}

vec4 get_reflect_refract_color(float incident, vec3 normal, vec3 eyeDirection, vec4 specularTexture, vec4 diffuseLight, vec4 diffuseColor, vec2 reflectionRefractionCoeff, out vec4 dynamicReflection)
{
	float diffuseAmount = clamp((diffuseLight.x + diffuseLight.y + diffuseLight.z) / 3.0, 0.0, 1.0);

	vec4 reflectCoeff = get_reflect_texture_color();

	mat3 environmentMatrix = mat3(render.environmentMatrix);
	vec3 eyeReflectionDirection = -eyeDirection * material.environmentDirection;

	vec3 reflectDirection = normalize(reflect(eyeReflectionDirection, normal));
	vec3 refractDirection = normalize(refract(eyeReflectionDirection, normal, material.refractDistortion));

	vec3 envReflectDirection = reflectDirection * environmentMatrix;
	vec3 envRefractDirection = refractDirection * environmentMatrix;

	dynamicReflection = get_dynamic_plane_color(reflectDirection, false);

	vec4 reflectColor = material.reflectColor * blend_reflect(get_environment_texture_color(envReflectDirection) * vec4(1.0 - float((renderState.dynamicReflection != 0) && modelProperties.dynamicReflection.disableEnvironment)), dynamicReflection);
	vec4 refractColor = material.refractColor * blend_reflect(get_environment_texture_color(envRefractDirection), get_dynamic_plane_color(refractDirection, true));

	vec4 reflectSpecularInfluence = mix(vec4(1.0), specularTexture, material.reflectSpecularInfluence);
	vec4 refractSpecularInfluence = mix(vec4(1.0), specularTexture, material.refractSpecularInfluence);

	vec4 reflectIntensity = reflectionRefractionCoeff.x * material.reflectAmount * reflectCoeff * reflectSpecularInfluence * reflectColor.a * ((material.environmentDirection > 0.0) ? render.mixer.reflect * mix(1.0, diffuseAmount, render.shadow.reflectionInfluence) : 1.0);
	vec4 refractIntensity = reflectionRefractionCoeff.y * material.refractAmount * reflectCoeff * refractSpecularInfluence * refractColor.a * render.mixer.refract;

	reflectIntensity *= fresnel(incident, material.reflectFresnel, material.reflectBias);
	refractIntensity *= fresnel(incident, material.refractFresnel, material.refractBias);

	if (material.reflectMode == 1) reflectIntensity = min(vec4(1.0), reflectIntensity);
	if (material.refractMode == 1) refractIntensity = min(vec4(1.0), refractIntensity);

	reflectColor *= reflectIntensity;
	refractColor *= refractIntensity;
	dynamicReflection *= reflectIntensity;

	vec4 finalColor = diffuseColor;

	if (material.refractMode <= 1)
		finalColor = finalColor * max(vec4(0.0), vec4(1.0) - refractIntensity);
	
	finalColor += refractColor;

	if (material.reflectMode <= 1)
		finalColor = finalColor * max(vec4(0.0), vec4(1.0) - reflectIntensity);

	finalColor += reflectColor;

	return finalColor;
}


float get_fog_opacity()
{
	float viewLength = length(base_viewPosition);

	if (render.fog.falloff < 2.5) // linear/exp
	{
		float fogOpacity = clamp((viewLength - render.fog.start) * render.fog.invDistance, 0.0, 1.0);
		return safe_pow(fogOpacity * render.fog.color.a, render.fog.falloff);
	}

	float fogOpacity = (1.0 - clamp(abs((render.fog.start - viewLength) * render.fog.invDistance), 0.0, 1.0)) * render.fog.color.a;
	return fogOpacity * fogOpacity;
}



uniform sampler2DArray shadowMapSampler, shadowRaySampler;
uniform samplerCube shadowCubemapSampler;

float sample_shadow_map(vec2 tc, float id)
{
	if (render.shadow.smoothSample)
	{
		float val = 0.0;

		float p0q0 = texture(shadowMapSampler, vec3(tc, id)).r;
		float p1q0 = texture(shadowMapSampler, vec3(tc + vec2(render.shadow.invMapSize.x, 0.0), id)).r;

		float p0q1 = texture(shadowMapSampler, vec3(tc + vec2(0.0, render.shadow.invMapSize.y), id)).r;
		float p1q1 = texture(shadowMapSampler, vec3(tc + render.shadow.invMapSize, id)).r;

		vec2 ab = fract(tc / render.shadow.invMapSize);

		float pInterp_q0 = mix(p0q0, p1q0, ab.x); 
		float pInterp_q1 = mix(p0q1, p1q1, ab.x); 

		return mix(pInterp_q0, pInterp_q1, ab.y);
	}
	else
		return texture(shadowMapSampler, vec3(tc, id)).r;
}

float getRand(vec2 co)
{
    return fract(sin(dot(co.xy, vec2(12.9898, 78.233))) * 43758.5453);
}

vec4 getQmcPosition(float i, float w, vec4 basePos, float radius, float jitter, vec3 discU, vec3 discV)
{
	// calculate a grid from 0...w(xy)
	vec2 xyGrid = vec2(mod(i, w) + 0.5, floor(i / w) + 0.5);

	// define a jitter offset from 0...1
	vec2 jitterOffset = vec2(0.5 - getRand(gl_FragCoord.xy / frameBufferSize.xy + vec2(i + w, i) * 1.0 / frameBufferSize.x), 0.5 - getRand(gl_FragCoord.yx / frameBufferSize.yx - vec2(i, i - w) * 1.0 / frameBufferSize.x)) * jitter;
			
	// place that jittered sample inside the grid
	vec2 gridSample = xyGrid + jitterOffset;

	// normalize the grid from 0...1
	gridSample *= 1.0 / w;

	// project that grid into a disc with equal stratas (but jittered)
	vec2 discSample = vec2(sqrt(gridSample.x) * cos(PI2 * gridSample.y), sqrt(gridSample.x) * sin(PI2 * gridSample.y)) * radius;

	// now calculate the real shadow point geometry (jittered)
	return (basePos + vec4(discU * discSample.x, 0.0) + vec4(discV * discSample.y, 0.0));
}

float qmcShadowLookupCube(float i, float w, float radius, float jitter, vec3 discU, vec3 discV, int shadowId, vec3 lightVector)
{
	vec3 lookup = lightVector;
	lookup *= vec3(-1.0, 1.0, -1.0);
	return texture(shadowCubemapSampler, normalize(getQmcPosition(i, w, vec4(lookup, 0.0), radius, jitter, discU, discV).xyz)).r;
}

float qmcShadowLookup(float i, float w, float radius, float jitter, vec3 discU, vec3 discV, int shadowId, mat4 shadowMatrix)
{
	// now calculate the real shadow point geometry (jittered) (world space radius to the shadow matrix!)
	vec4 shadowPoint = shadowMatrix * getQmcPosition(i, w, base_worldPosition, radius, jitter, discU, discV);
	shadowPoint /= shadowPoint.w;
	
	if(shadowPoint.x >= 0.0 && shadowPoint.x <= 1.0 &&
	   shadowPoint.y >= 0.0 && shadowPoint.y <= 1.0)
	{
		// finally, sample the shadow map at this point
		return sample_shadow_map(shadowPoint.xy, float(shadowId));	
	}
	else
		return 9999999.0;
}

// calculate correct shadow samples and take into account depth map accuracy issues for flat surfaces. the returned value is added to the shadow term since the comparison is done inline
float qmcShadowLookupComp(float i, float w, float radius, float jitter, vec3 discU, vec3 discV, int shadowId, mat4 shadowMatrix, float sampleDepth)
{
	// now calculate the real shadow point geometry (jittered) (world space radius to the shadow matrix!)
	vec4 shadowPoint = shadowMatrix * getQmcPosition(i, w, base_worldPosition, radius, jitter, discU, discV);
	shadowPoint /= shadowPoint.w;
	
	if(shadowPoint.x >= 0.0 && shadowPoint.x <= 1.0 &&
	   shadowPoint.y >= 0.0 && shadowPoint.y <= 1.0)
	{
		return (sample_shadow_map(shadowPoint.xy, float(shadowId)) < (shadowPoint.z - abs(shadowPoint.z - sampleDepth) * render.shadow.softBlurDepthBias)) ?  0.0 : 1.0;
	}
	else
		return 1.0;
}

void get_shadow_sss(int shadowId, vec3 lightVector, mat4 shadowMatrix, mat4 projectionMatrix, float bias, float sssBias, float diffusion, float darkness, out float shadow, out float subSurface, bool isPointLight)
{
	shadow = 1.0;
	subSurface = 0.0;

	if (shadowId < 0)
		return;

	bool shadowsEnabled = render.shadow.enabled && material.receiveShadow;

	// raytraced shadows
	if (shadowsEnabled && render.shadow.rayTraced && renderState.rayTracedShadows)
	{
		float viewDistance = length(base_viewPosition);
		vec4 shadowValue = texelFetch(shadowRaySampler, ivec3(gl_FragCoord.xy * viewportScale + viewportOffset, shadowId), 0);
		
		vec2 shadowDistance = abs(shadowValue.yw - viewDistance);
		if (abs(shadowDistance.x - shadowDistance.y) < 5.0)
			shadow = (shadowValue.x + shadowValue.z) * 0.5;
		else if (shadowDistance.x < shadowDistance.y || shadowValue.w < 0.1)
			shadow = shadowValue.x;
		else
			shadow = shadowValue.z;

		shadow = (darkness > 1.0) ? safe_pow(shadow, darkness) : mix(1.0, shadow, darkness);

		shadow = mix(1.0, shadow, render.mixer.shadows);
	}

	if (base_worldPosition.w <= 0.0 || !renderState.shadowMaps)
		return;

	vec4 shadowVertexCubemapSpace;
	vec4 shadowVertexMapSpace;
	float compZ = 0.0;
	float compZSSS = 0.0;

	// calculate each depth comparison value for shadow maps and shadow cube maps
	if(isPointLight == false)
	{
		shadowVertexMapSpace = shadowMatrix * base_worldPosition;
		compZ = shadowVertexMapSpace.z - bias;
		compZ /= shadowVertexMapSpace.w;
		compZ += 0.00001;

		compZSSS = shadowVertexMapSpace.z - sssBias;
		compZSSS /= shadowVertexMapSpace.w;
		compZSSS += 0.00001;
	}
	else
	{
		vec3 absLV = abs(lightVector);
		compZ = -max(absLV.x, max(absLV.y, absLV.z));
		shadowVertexCubemapSpace = projectionMatrix * vec4(0.0, 0.0, compZ, 1.0);
		compZ = ((shadowVertexCubemapSpace.z - bias) / shadowVertexCubemapSpace.w) * 0.5 + 0.5;	
		compZ += 0.00001;
		
		// ToDo: SSS compZSSS
	}

	// define jitter disc vectors for this sample
	vec3 discU = normalize(base_worldTangent.xyz);
	vec3 discV = normalize(cross(base_worldNormal, discU) * base_worldTangent.w);

	// shadow maps: soft PCF shadows (monte carlo strata sampling) in world space (instead of usual image space)
	if (shadowsEnabled && !render.shadow.rayTraced)
	{
		// disc vectors for this sample
		vec3 discU = normalize(base_worldTangent.xyz);
		vec3 discV = normalize(cross(base_worldNormal, discU) * base_worldTangent.w);

		float w = render.shadow.softSamples * render.shadow.softSamples;
		float div = 0.0;			// sample divisor
		float penumbraRadius = 0.0;	// radius used for diffuse penumbra sampling

		// first step: if the light has a penumbra based on depth, sample in the whole diffusion area in order to detect fragments that
		// affect the penumbra, but weigh them on their distance to the occluder
		if(diffusion > 0.0)
		{
			
			if(isPointLight == false)
			{
				for(float i = 0.0; i < w; i++)
				{
					div += 1.0;
					float dl = qmcShadowLookup(i, render.shadow.softSamples, 100.0 + 2.0 * penumbraRadius / div, render.shadow.jitter, discU, discV, shadowId, shadowMatrix);
					penumbraRadius += diffusion * max(0.0, (compZ - dl) * shadowVertexMapSpace.w)  / render.shadow.penumbraDepth;				
				}
			}
			else
			{
				for(float i = 0.0; i < w; i++)
				{
					div += 1.0;
					float dl = qmcShadowLookupCube(i, render.shadow.softSamples, 100.0 + 2.0 * penumbraRadius / div, render.shadow.jitter, discU, discV, shadowId, lightVector);
					penumbraRadius += diffusion * max(0.0, (compZ - dl) * shadowVertexCubemapSpace.w)  / render.shadow.penumbraDepth;				
				}
			}
				
			penumbraRadius /= div;
			div = 0.0;		
		}

		// next sample in the given soft blur radius + penumbra radius and fetch all samples that add to the shadow
		if(isPointLight == false)
		{
			for(float i = 0.0; i < w; i++)
			{
				div += 1.0;	
				shadow += qmcShadowLookupComp(i, render.shadow.softSamples, render.shadow.softRadius + penumbraRadius, render.shadow.jitter, discU, discV, shadowId, shadowMatrix, compZ);
			}
		}
		else
		{
			for(float i = 0.0; i < w; i++)
			{
				div += 1.0;
				float d = qmcShadowLookupCube(i, render.shadow.softSamples, render.shadow.softRadius + penumbraRadius, render.shadow.jitter, discU, discV, shadowId, lightVector);
				shadow += (d < compZ) ?  0.0 : 1.0;
			}
		}
		

		// calculate the average shadow
		shadow = (shadow - 1.0) / div;
		
		// adjust darkness factor accordingly
		shadow = (darkness > 1.0) ? safe_pow(shadow, darkness) : mix(1.0, shadow, darkness);

		// apply gamma
		shadow = safe_pow(shadow, render.shadow.gamma);

		shadow = mix(1.0, shadow, render.mixer.shadows);
	}

	

	// 2. calculate SSS
	if (render.subSurface.enabled && material.subSurface.enabled)
	{
		// disc vectors for this sample
		vec3 discU = normalize(shadowMatrix * vec4(1.0, 0.0, 0.0, 0.0)).xyz;
		vec3 discV = normalize(shadowMatrix * vec4(0.0, 1.0, 0.0, 0.0)).xyz;
		
		float w = render.subSurface.samples * render.subSurface.samples;

		if(isPointLight == false)
		{
			for(float i = 0.0; i < w; i++)
			{
				float d = qmcShadowLookup(i, render.subSurface.samples, material.subSurface.diffusion * render.subSurface.diffusion, render.subSurface.jitter, discU, discV, shadowId, shadowMatrix);
				// add the SSS value if that point is occluded
				subSurface += (d < compZSSS) ?  0.0 : 1.0;
			}
		}
		else
		{
			for(float i = 0.0; i < w; i++)
			{
				float d = qmcShadowLookupCube(i, render.subSurface.samples, material.subSurface.diffusion * render.subSurface.diffusion, render.subSurface.jitter, discU, discV, shadowId, lightVector);
				// add the SSS value if that point is occluded
				subSurface += (d < compZSSS) ?  0.0 : 1.0;
			}
		}

		// build the average SSS factor
		subSurface = subSurface / w;
		subSurface = safe_pow(clamp(subSurface - material.subSurface.absorption * render.subSurface.absorptionMultiplier, 0.0, 1.0), material.subSurface.absorptionExponent * render.subSurface.falloffMultiplier); // todo: avoid banding here 
		subSurface *= render.mixer.subSurface;
	}
}



const vec4 lumaCoefficient = vec4(0.2126, 0.7152, 0.0722, 0.0);

void calculate_lights(vec3 normal, vec3 eyeDirection, float roughness, float specularShininess, float specularSize, out float totalShadow, out vec4 diffuseLight, out vec4 specularLight)
{
	diffuseLight = vec4(0.0);
	specularLight = vec4(0.0);
	totalShadow = 0.0;
	
	for (int i = 0; i < numLights; i++)
	{
		float shadowValue, subSurface;

		vec4 lightVector = lights[i].position - base_worldPosition;
		float lightDistance = length(lightVector.xyz);

		get_shadow_sss(lights[i].shadowId, lightVector.xyz, lights[i].shadowMatrix, lights[i].projectionMatrix, lights[i].shadowBias, render.subSurface.sssBias, lights[i].diffusion, lights[i].darkness, shadowValue, subSurface,  lights[i].type == 2);

		float luminosity = 1.0 / (1.0 + lightDistance * lights[i].falloff + lightDistance * lightDistance * lights[i].falloff * 0.2);

		// diffuse
		vec3 lightDirection = (lights[i].type == 1) ? lights[i].direction.xyz : normalize(lightVector).xyz;
		float ndotl = max(0.0, dot(lightDirection, normal));

		float lightExponent = 1.0;
		if (render.subSurface.enabled && material.subSurface.enabled)
			lightExponent = material.subSurface.penetrationExponent;
		float diffuseCoeff = safe_pow(ndotl, lightExponent) * shadowValue * luminosity;
		float sssDiffuseCoeff = safe_pow(max(0.0, min(1.0, dot(lightDirection, normal) - render.subSurface.lightBlending)), lightExponent) * shadowValue * luminosity;

		if (lights[i].type == 3) // spot light
		{
			float spotEffect = dot(lights[i].direction.xyz, -lightDirection);
			float spotSideFalloff = 0.0;
			
			if (spotEffect > lights[i].cosCone)
			{
				float feather = 1.0;

				if (lights[i].feather > 0.0)
				{
					feather = max(0.0, (acos(lights[i].cosCone) - acos(spotEffect)) / acos(lights[i].cosCone));
					feather = clamp(feather / lights[i].feather, 0.0, 1.0);
				}
				
				spotSideFalloff = clamp(safe_pow(smoothstep(0.0, 1.0, feather), 2.0), 0.0, 1.0);
			}

			diffuseCoeff *= spotSideFalloff;
			subSurface *= spotSideFalloff;
			shadowValue = mix(1.0, shadowValue, spotSideFalloff);
		}

		float matteLightMix = mix(1.0, render.matteShadow.lightInfluence, material.matteShadow);
		float lightValue = mix(1.0, luminosity * dot(lights[i].diffuse.xyz, vec3(1.0 / 3.0)), matteLightMix);
		totalShadow += min(1.0, lightValue * (1.0 - shadowValue)); 

		// fade out shadow based on the opacity
		totalShadow = mix(totalShadow, mix(0.0, totalShadow, render.matteShadow.opacity), material.matteShadow);

		diffuseLight += (diffuseCoeff * lights[i].diffuse) * render.mixer.diffuse * material.diffuseAmount;

		// sub surface
		float diffLightIntensity = dot(lights[i].diffuse, lumaCoefficient);

		vec4 subSurfaceColor = mix(material.subSurface.color, lights[i].diffuse * material.subSurface.color, dot(material.subSurface.color, lumaCoefficient) * render.subSurface.tintFactor);

		diffuseLight += subSurfaceColor * clamp(subSurface - sssDiffuseCoeff, 0.0, 1.0) * material.subSurface.intensity * render.subSurface.intensity * diffLightIntensity;

		// specular
		if (roughness >= 0.0)
		{
			// cook-torrance
			vec3 halfVector = normalize(lightDirection + eyeDirection);
			float ndoth = max(0.0, dot(normal, halfVector));

			float roughnessAdjusted = max(roughness, 0.04) * 0.72 + 0.04;
		
			float alpha = roughnessAdjusted * roughnessAdjusted;
			float alphaSqr = alpha * alpha;

			float dDenom = (ndoth * ndoth) * (alphaSqr - 1.0) + 1.0;
			float D = alphaSqr / (PI * dDenom * dDenom);

			float k = alpha / 2.0;

			float ndotv = max(0.0, dot(normal, eyeDirection));

			float Gv = 1.0 / (ndotv * (1.0 - k) + k);
			float Gl = 1.0 / (ndotl * (1.0 - k) + k);

			float specularValue = (D * Gv * Gl / 4.0) * ndotv;

			float specularCompression = render.outputProperties.specularCompression * min(1.0, max(0.0, specularValue - 1.0) * 100.0); // 0-1 is always uncompressed

			specularLight += mix(specularValue, log2(specularValue + 1.0), specularCompression) * lights[i].diffuse * diffuseCoeff;
		}
		else
		{
			vec3 reflectDir = normalize(reflect(-lightDirection, normal));
			float specularDot = max(0.0, dot(reflectDir, eyeDirection));
			float specularAmount = safe_pow(clamp(specularDot * specularSize, 0.0, 1.0), specularShininess * 640.0);
		
			specularLight += specularAmount * lights[i].diffuse * luminosity * min(1.0, ndotl * 10.0) * shadowValue;
		}
	}
}

void calculate_lighting(vec3 normal, vec3 eyeDirection, out float totalShadow, out vec4 ambientLight, out vec4 diffuseLight, out vec4 specularLight)
{
	ambientLight = ambientLights;
	
	calculate_lights(normal, eyeDirection, -1.0, material.specularShininess, material.specularSize, totalShadow, diffuseLight, specularLight);

	//
	ambientLight *= render.mixer.ambient * material.ambientAmount;
	specularLight *= render.mixer.specular * material.specularAmount;

	float ambientLightInfluence = mix(dot(ambientLight.xyz, vec3(1.0 / 3.0)), 0.0, material.matteShadow);

	totalShadow = (numLights == 0) ? 0.0 : clamp(totalShadow / float(numLights) - ambientLightInfluence, 0.0, 1.0);
}


vec4 sample_texture_channel(sampler2D textureSampler, const Channel channel, vec4 defaultColor);

uniform sampler2D occlusionSampler;

vec4 get_occlusion_texture_color()
{
	return sample_texture_channel(occlusionSampler, material.occlusionChannel, vec4(1.0));
}


uniform samplerCube iblSampler;
uniform int uHasCustomEnv;
uniform int uStudioProcedural;
uniform int uStudioPreset;
uniform float uMaterialMetallic;
uniform float uMaterialRoughness;

vec3 sample_custom_env_lod(vec3 rDir, float targetLod, float flatWeight, out float outIsMono)
{
	vec3 dir = normalize(rDir + vec3(0.0, 0.0, 1e-5));
	float rawU = atan(dir.x, dir.z) / (PI * 1.85);
	float rawV = asin(clamp(dir.y, -1.0, 1.0)) / (PI * 1.05);
	float cTilt = 0.857;
	float sTilt = 0.515;
	vec2 diagUv = vec2(rawU * cTilt - rawV * sTilt, (rawU * sTilt + rawV * cTilt) * 0.62);
	vec2 envUv = (diagUv + 0.5) * render.environmentChannel.uvRepeat + render.environmentChannel.uvOffset;
	ivec2 envSz = textureSize(environmentSampler, 0);
	float maxDim = float(max(envSz.x, envSz.y));
	float maxLod = max(0.0, log2(max(maxDim, 1.0)) - 1.0);
	float lod = clamp(targetLod, 0.0, min(maxLod, 4.5));
	vec4 envSample = textureLod(environmentSampler, envUv, lod);
	vec3 col = clamp(envSample.rgb, vec3(0.0), vec3(4.0));
	col = mix(col, max(vec3(0.0), vec3(1.0) - col), render.environmentChannel.invert);
	float cMax = max(col.r, max(col.g, col.b));
	float cMin = min(col.r, min(col.g, col.b));
	float monoMask = 1.0 - smoothstep(0.05, 0.22, cMax - cMin);
	outIsMono = monoMask;
	float shapedLuma = clamp(dot(col, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
	if (monoMask > 0.01) {
		float radU = atan(dir.x, dir.z);
		float radV = asin(clamp(dir.y, -1.0, 1.0));
		vec2 zoomDiag = vec2(radU * cTilt - radV * sTilt, radU * sTilt + radV * cTilt) * vec2(0.105, 0.090);
		vec2 zoomUv = (zoomDiag + 0.5) * render.environmentChannel.uvRepeat + render.environmentChannel.uvOffset;
		vec3 zoomCol = clamp(textureLod(environmentSampler, zoomUv, lod).rgb, vec3(0.0), vec3(4.0));
		zoomCol = mix(zoomCol, max(vec3(0.0), vec3(1.0) - zoomCol), render.environmentChannel.invert);
		float envLuma = dot(zoomCol, vec3(0.2126, 0.7152, 0.0722));
		float softCurve = smoothstep(0.08, 0.94, envLuma);
		shapedLuma = pow(clamp(mix(envLuma, softCurve, 0.35), 0.0, 1.0), 1.35);
		float hemiGrad = clamp(0.5 + 0.5 * (-dir.x * 0.45 + dir.y * 0.65), 0.0, 1.0);
		vec3 obsidianBase = mix(vec3(0.052, 0.056, 0.068), vec3(0.105, 0.114, 0.134), hemiGrad);
		vec3 sapphireMid = mix(vec3(0.15, 0.19, 0.30), vec3(0.13, 0.17, 0.27), clamp(flatWeight, 0.0, 1.0));
		vec3 silverChromePeak = mix(vec3(0.78, 0.82, 0.89), vec3(0.50, 0.54, 0.62), clamp(flatWeight, 0.0, 1.0));
		vec3 chromeMono = mix(obsidianBase, sapphireMid, smoothstep(0.04, 0.50, shapedLuma));
		chromeMono = mix(chromeMono, silverChromePeak, smoothstep(0.52, 0.92, shapedLuma));
		col = mix(col, chromeMono, monoMask);
	}

	float metalChrome = smoothstep(0.65, 0.85, clamp(uMaterialMetallic, 0.0, 1.0));
	float tintMax = max(render.environmentTint.r, max(render.environmentTint.g, render.environmentTint.b));
	float tintMin = min(render.environmentTint.r, min(render.environmentTint.g, render.environmentTint.b));
	float tintLuma = dot(render.environmentTint.rgb, vec3(0.2126, 0.7152, 0.0722));
	float tintSat = tintMax - tintMin;
	vec3 tintHue = tintMax > 1e-3 ? (render.environmentTint.rgb / tintMax) : vec3(1.0);
	float shoulder = 4.0 * shapedLuma * (1.0 - shapedLuma);
	float angleWeight = (1.0 - clamp(flatWeight, 0.0, 1.0)) * (0.25 + 0.75 * smoothstep(0.05, 0.55, shapedLuma));
	float frontTintScale = mix(0.36, 0.22, clamp(flatWeight, 0.0, 1.0));
	float selectiveAmt = clamp(shoulder * frontTintScale + angleWeight * 0.46, 0.0, 0.52) * step(0.04, tintSat);
	vec3 selectiveTint = mix(vec3(1.0), tintHue, selectiveAmt) * mix(1.0, tintMax, 0.35);
	vec3 fullTint = mix(vec3(max(tintLuma, tintMax * 0.45)), render.environmentTint.rgb, 0.72);
	vec3 finalTint = mix(fullTint, selectiveTint, monoMask * metalChrome);
	return max(col, vec3(0.0)) * render.environmentExposure * finalTint;
}

vec3 sample_custom_env(vec3 rDir, float rough, float flatWeight, out float outIsMono)
{
	float rClamped = clamp(rough, 0.0, 1.0);
	float edgeLod = mix(rClamped * 0.9 + 0.12, rClamped * 1.4 + 0.45, smoothstep(0.05, 0.35, rClamped));
	float flatLod = mix(rClamped * 1.0 + 0.18, rClamped * 1.5 + 0.55, smoothstep(0.05, 0.35, rClamped));
	float targetLod = mix(edgeLod, flatLod, clamp(flatWeight, 0.0, 1.0));
	return sample_custom_env_lod(rDir, targetLod, flatWeight, outIsMono);
}

vec3 sample_studio_env(vec3 rDir, float rough, int presetId)
{
	vec3 dir = normalize(rDir + vec3(0.0, 0.0, 1e-5));
	float y = clamp(dir.y, -1.0, 1.0);
	float az = atan(dir.x, abs(dir.z) > 1e-4 || abs(dir.x) > 1e-4 ? dir.z : 1.0);

	// Softbox sharpness softens cleanly with roughness (low rough = razor-sharp chrome bands)
	float sharpness = mix(1.0, 0.16, clamp(rough, 0.0, 1.0));
	float stripTilt = dir.y * 0.78 + dir.x * 0.48 - dir.z * 0.22;
	float stripTiltB = dir.y * 0.76 - dir.x * 0.50 - dir.z * 0.24;

	// Dark mirror obsidian + glossy silver-steel chrome studio + subtle ~15% deep sapphire grazing accent
	vec3 darkBand = vec3(0.018, 0.022, 0.032);
	vec3 midBand = vec3(0.075, 0.090, 0.125);
	vec3 stripHi = vec3(0.72, 0.78, 0.88);
	vec3 rimAccent = vec3(0.08, 0.14, 0.28);

	if (presetId == 1) {
		darkBand = vec3(0.016, 0.020, 0.030);
		midBand = vec3(0.080, 0.094, 0.128);
		stripHi = vec3(0.76, 0.82, 0.90);
		rimAccent = vec3(0.09, 0.15, 0.28);
	} else if (presetId == 2) {
		darkBand = vec3(0.012, 0.008, 0.036);
		midBand = vec3(0.04, 0.10, 0.22);
		stripHi = vec3(0.32, 1.15, 1.50);
		rimAccent = vec3(1.05, 0.22, 0.85);
	} else if (presetId == 3) {
		darkBand = vec3(0.020, 0.011, 0.008);
		midBand = vec3(0.10, 0.06, 0.03);
		stripHi = vec3(1.50, 1.00, 0.48);
		rimAccent = vec3(0.28, 0.34, 0.58);
	} else if (presetId == 4) {
		darkBand = vec3(0.008, 0.018, 0.048);
		midBand = vec3(0.04, 0.10, 0.24);
		stripHi = vec3(1.15, 1.40, 1.75);
		rimAccent = vec3(0.16, 0.38, 0.95);
	}

	// Studio softbox bands + grazing chrome wrap
	float wPad = 0.12 * (1.0 - sharpness);
	float mainStrip = smoothstep(0.30 - wPad, 0.42, stripTilt) * (1.0 - smoothstep(0.54, 0.68 + wPad, stripTilt));
	float topStrip = smoothstep(0.60 - wPad, 0.82, y) * (0.45 + 0.55 * cos(az - 0.45));
	float lowSweep = smoothstep(-0.66 - wPad, -0.52, stripTiltB) * (1.0 - smoothstep(-0.44, -0.30 + wPad, stripTiltB));
	float grazingRim = pow(clamp(1.0 - abs(dir.z), 0.0, 1.0), mix(3.2, 1.6, rough));
	float sideKeyA = pow(max(0.0, cos(az - 1.25)), mix(10.0, 3.5, rough)) * smoothstep(-0.20, 0.60, y);
	float sideKeyB = pow(max(0.0, cos(az + 2.05)), mix(10.0, 3.5, rough)) * smoothstep(-0.25, 0.55, y);

	float skyGrad = smoothstep(-0.25, 0.85, y);
	vec3 col = mix(darkBand, midBand, skyGrad * 0.65);
	col += stripHi * (mainStrip * 0.88 + topStrip * 0.82 + sideKeyA * 0.72);
	col += rimAccent * (sideKeyB * 0.45 + lowSweep * 0.42 + grazingRim * 0.28);

	if (presetId <= 1) {
		float dzBand = dir.z * 2.4;
		float bevelBand = exp(-(dzBand * dzBand)) * mix(1.0, 0.45, rough);
		float ringMod = 0.78 + 0.22 * cos(az * 2.0 - 0.9);
		col += vec3(0.70, 0.75, 0.86) * bevelBand * ringMod;

		// High-contrast diagonal liquid-chrome softbox bands slicing across front faces
		float frontMask = smoothstep(0.18, 0.78, dir.z);
		float diagCoord = dir.x * 0.64 + dir.y * 0.77;
		float bandBlur = 0.055 * (1.0 - sharpness * 0.55);
		float silverBandA = smoothstep(0.04 - bandBlur, 0.10, diagCoord) * (1.0 - smoothstep(0.16, 0.24 + bandBlur, diagCoord));
		float silverBandB = smoothstep(-0.26 - bandBlur, -0.19, diagCoord) * (1.0 - smoothstep(-0.12, -0.05 + bandBlur, diagCoord));
		float steelGrad = smoothstep(-0.34, 0.34, diagCoord * 0.85 + dir.y * 0.25);
		vec3 obsidianTrough = vec3(0.032, 0.038, 0.054);
		vec3 midSteel = vec3(0.12, 0.15, 0.21);
		vec3 silverStreakA = vec3(0.32, 0.38, 0.48);
		vec3 silverStreakB = vec3(0.20, 0.26, 0.40) * 0.65;
		vec3 sapphireEdge = vec3(0.12, 0.30, 0.85) * smoothstep(-0.08, -0.28, dir.x - dir.y * 0.5);
		vec3 frontChrome = mix(obsidianTrough, midSteel, steelGrad * 0.62);
		frontChrome += silverStreakA * silverBandA + silverStreakB * silverBandB + sapphireEdge * 0.45;
		col = mix(col, frontChrome, frontMask * 0.88);
	}

	// Crisp horizon shadow notch to separate dark base from upper softbox reflection
	float darkSplit = exp(-abs(stripTilt - 0.16) * 14.0) * sharpness;
	col *= (1.0 - 0.38 * darkSplit);

	float envTintLuma = dot(render.environmentTint.rgb, vec3(0.2126, 0.7152, 0.0722));
	vec3 softEnvTint = mix(vec3(envTintLuma), render.environmentTint.rgb, 0.14);
	return max(col, vec3(0.0)) * render.environmentExposure * softEnvTint;
}

vec3 aces_filmic_tonemap(vec3 x)
{
	const float a = 2.51;
	const float b = 0.03;
	const float c = 2.43;
	const float d = 0.59;
	const float e = 0.14;
	return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3(0.0), vec3(1.0));
}

vec4 get_ibl_texture_color(vec3 direction, float lod)
{
	if (modelProperties.dynamicReflection.disableEnvironment)
		return vec4(0.0);

	Channel textureChannel = material.environmentChannel;
	if (renderState.globalEnvironment) textureChannel = render.environmentChannel;

	if (textureChannel.uvRepeat != vec2(1.0) || textureChannel.uvOffset != vec2(0.0))
	{
		float latitude = atan(direction.x, direction.z) / PI2 + 0.5;
		float longitude = atan(direction.y, sqrt(direction.x*direction.x + direction.z*direction.z)) / PI + 0.5;

		vec2 transformedUV = vec2(latitude, longitude) * textureChannel.uvRepeat + textureChannel.uvOffset;

		transformedUV.y = mod(transformedUV.y, 1.0);

		vec2 transformedAngle = vec2((transformedUV.x - 0.5) * PI2, (transformedUV.y - 0.5) * PI);

		vec2 cosAngle = cos(transformedAngle), sinAngle = sin(transformedAngle);

		direction = vec3(cosAngle.y * sinAngle.x, sinAngle.y, cosAngle.y * cosAngle.x);
	}

	vec4 environment = textureLod(iblSampler, direction, lod);

	environment.a *= textureChannel.amount;

	environment = contrast_saturation(environment, textureChannel.gamma * render.environmentGamma, textureChannel.contrast, textureChannel.saturation, textureChannel.brightness * render.environmentExposure, textureChannel.levelInput, textureChannel.levelOutput);

	environment.rgb = mix(environment.rgb, max(vec3(0.0), vec3(1.0) - environment.rgb), textureChannel.invert);

	return environment * render.environmentTint;
}

vec4 blend_reflect_pbr(const vec4 baseReflection, const vec4 dynamicReflection)
{
	return baseReflection * (1.0 - dynamicReflection.a) + dynamicReflection;
}

vec4 get_dynamic_pbr_color(vec3 direction, bool refract, float lod)
{
	vec4 dynamicReflection = vec4(0.0);

	if (renderState.dynamicReflection == 0)
		return dynamicReflection;

	if (renderState.dynamicReflection == 1 && !refract)
	{
		if (modelProperties.dynamicReflection.clipMirror != 0)
		{
			float relativePosition = dot((base_worldPosition - baseModelMatrix * modelProperties.dynamicReflection.offset).xyz, mat3(baseModelMatrix) * modelProperties.dynamicReflection.reflectDirection.xyz);

			if ((relativePosition < 0.0 && modelProperties.dynamicReflection.clipMirror == 1) ||
				(relativePosition > 0.0 && modelProperties.dynamicReflection.clipMirror == 2))
				return dynamicReflection;
		}

		vec3 normal = get_normal_texture();

		vec4 planeReflectionPosition = dynamicPlaneMatrix * base_worldPosition;
		planeReflectionPosition.xy = 0.5 * planeReflectionPosition.xy + 0.5 * planeReflectionPosition.w + normal.xy * base_worldScale * 0.25;

		dynamicReflection = textureProjLod(dynamicReflectSampler, planeReflectionPosition, lod);
	}
	else if (renderState.dynamicReflection == 2)
	{
		direction.y = -direction.y;
		dynamicReflection = textureLod(dynamicReflectCubeSampler, direction, lod);
	}

	return dynamicReflection;
}

vec4 get_pbr_color(vec3 direction, float lod, bool refraction, out vec4 dynamicColor)
{
	mat3 environmentMatrix = mat3(render.environmentMatrix);

	vec4 iblColor = get_ibl_texture_color(direction * environmentMatrix, lod) * material.environmentMultiplier;

	dynamicColor = get_dynamic_pbr_color(direction, refraction, lod);

	return blend_reflect_pbr(iblColor, dynamicColor);
}

vec4 calculate_pbr(vec4 diffuseColor, vec3 normal, vec3 eyeDirection, out float totalShadow, out vec4 dynamicReflection, vec4 pbrCoeff)
{
	vec4 reflectTexture = min(vec4(1.0), get_reflect_texture_color());
	float metParam = clamp(uMaterialMetallic, 0.0, 1.0);
	float roughParam = clamp(uMaterialRoughness, 0.04, 1.0);
	float rawSpecR = clamp(1.0 - get_specular_texture_color().x * material.specularShininess, 0.04, 1.0);
	float baseRough = mix(roughParam, rawSpecR, 0.25);

	// Separate flat front face vs slanted bevel ring using fwidth-anti-aliased object-space normal
	vec3 nObj = normalize(base_objNormal + vec3(0.0, 0.0, 1e-6));
	float nObjXy = length(nObj.xy);
	float nObjZ = abs(nObj.z);
	float fwXy = max(fwidth(nObjXy), 0.025);
	float fwZ = max(fwidth(nObjZ), 0.025);
	float flatFrontMask = smoothstep(0.30 + fwXy, 0.08 - fwXy, nObjXy) * smoothstep(0.72 - fwZ, 0.94 + fwZ, nObjZ);
	float rawBevel = smoothstep(0.28 - fwXy, 0.54 + fwXy, nObjXy) * smoothstep(0.14 - fwZ, 0.34 + fwZ, nObjZ);
	float bevelMask = pow(clamp(rawBevel, 0.0, 1.0), 2.3);

	// Smooth dark obsidian side walls with controlled roughness so thin loops never stripe
	float sideMask = smoothstep(0.30, 0.06, nObjZ);
	float effectiveRough = mix(baseRough, clamp(baseRough + 0.24, 0.30, 0.48), sideMask);

	float ndv = clamp(dot(normal, eyeDirection), 0.0, 1.0);
	float fresnelPow = pow(clamp(1.0 - ndv, 0.0, 1.0), 4.0);
	float nonMetal = 1.0 - metParam;

	// Heavy gunmetal-chrome F0 preserving genuine cobalt reflections
	vec3 neutralChrome = vec3(0.92, 0.94, 0.98);
	float diffLuma = dot(diffuseColor.rgb, vec3(0.2126, 0.7152, 0.0722));
	float customMetal = (uHasCustomEnv != 0 && metParam > 0.5) ? 1.0 : 0.0;
	vec3 softDiffuse = mix(vec3(diffLuma), diffuseColor.rgb, mix(0.25, 0.14, customMetal));
	vec3 tintedMetalF0 = mix(neutralChrome, max(softDiffuse, vec3(0.50)), mix(0.22, 0.12, customMetal));
	float specTintMax = max(material.specularColor.r, max(material.specularColor.g, material.specularColor.b));
	float specTintMin = min(material.specularColor.r, min(material.specularColor.g, material.specularColor.b));
	if (specTintMax - specTintMin > 0.08) {
		float specLuma = dot(material.specularColor.rgb, vec3(0.2126, 0.7152, 0.0722));
		float warmBias = clamp((material.specularColor.r - material.specularColor.b) * 1.5, 0.0, 1.0);
		vec3 softSpec = mix(vec3(max(specLuma, 0.62)), material.specularColor.rgb, mix(0.45, 0.76, warmBias));
		float coolWeight = mix(0.12, 0.38, 1.0 - flatFrontMask);
		float specBlend = mix(coolWeight, mix(0.32, 0.70, warmBias), warmBias);
		tintedMetalF0 = mix(tintedMetalF0, softSpec * 0.94, specBlend);
		tintedMetalF0 = mix(tintedMetalF0, neutralChrome, customMetal * (1.0 - warmBias) * mix(0.35, 0.65, flatFrontMask));
	}
	vec3 F0 = mix(vec3(0.04) * material.specularColor.rgb, tintedMetalF0, metParam);
	vec3 fresnelTerm = F0 + (vec3(1.0) - F0) * fresnelPow;
	vec4 metallicAmount = vec4(fresnelTerm * clamp(reflectTexture.rgb * max(material.reflectAmount, metParam * 0.95), vec3(0.0), vec3(1.15)), 1.0);

	// Direct lighting: preserve directional 3D studio key/rim contrast on tilted faces and bevels
	float tiltAmount = smoothstep(0.10, 0.32, 1.0 - abs(normal.z));
	vec3 studioKeyDir = normalize(vec3(-0.55, 0.65, 0.52));
	vec3 studioRimDir = normalize(vec3(0.45, -0.72, 0.52));
	vec3 studioFillDir = normalize(vec3(0.65, 0.40, 0.64));
	vec3 cobaltKeyDir = normalize(vec3(-0.56, 0.50, 0.66));

	vec4 diffuseLight, specularLight;
	calculate_lights(normal, eyeDirection, effectiveRough, 1.0, 1.0, totalShadow, diffuseLight, specularLight);
	float slMax = max(specularLight.r, max(specularLight.g, specularLight.b));
	float slMin = min(specularLight.r, min(specularLight.g, specularLight.b));
	if (slMax - slMin > 0.06 && metParam > 0.5) {
		float slLuma = dot(specularLight.rgb, vec3(0.2126, 0.7152, 0.0722));
		specularLight.rgb = mix(specularLight.rgb, vec3(slLuma), 0.25);
	}
	float uprightFlat = flatFrontMask * (1.0 - tiltAmount * 0.75);
	specularLight.rgb = specularLight.rgb / (vec3(1.0) + specularLight.rgb * mix(0.28, 1.15, uprightFlat * metParam));
	specularLight.rgb *= mix(1.0, mix(0.82, 0.65, customMetal), metParam) * mix(1.0, mix(0.42, 0.28, customMetal), uprightFlat * metParam);

	vec4 ambientLight = ambientLights * render.mixer.ambient * material.ambientAmount * nonMetal;

	float totalDiffuse = clamp(dot(diffuseLight.xyz, vec3(1.0 / 3.0)), 0.0, 1.0);

	float ambientLightInfluence = mix(dot(ambientLight.xyz, vec3(1.0 / 3.0)), 0.0, material.matteShadow);

	totalShadow = (numLights == 0) ? 0.0 : clamp(totalShadow / float(numLights) - ambientLightInfluence, 0.0, 1.0);

	specularLight *= render.mixer.specular * material.specularAmount * pbrCoeff.w;
	diffuseLight = diffuseLight * nonMetal + ambientLight;

	// Indirect HDRI reflection using wide sweeping S_TextureLoops projection (crisp mirror at rough < 0.15)
	float metallicAmountSqrt = sqrt(clamp(length(reflectTexture.xyz), 0.0, 1.0));
	vec3 reflectDirection = normalize(reflect(-eyeDirection, normal));
	vec2 domeScale = (uHasCustomEnv != 0) ? vec2(0.14, 0.12) : vec2(0.14, 0.16);
	vec3 envReflectDir = normalize(reflectDirection + vec3(base_worldPosition.x * domeScale.x, base_worldPosition.y * domeScale.y, 0.0) * (0.08 + 0.92 * flatFrontMask));
	vec3 refractDirection = normalize(refract(-eyeDirection, normal, material.refractDistortion * metallicAmountSqrt));
	float pbrLod = effectiveRough * 5.2;

	mat3 environmentMatrix = mat3(render.environmentMatrix);
	vec4 pbrEnvColor;
	float customIsMono = 0.0;
	float cobaltAlign = pow(max(dot(reflectDirection, cobaltKeyDir), 0.0), 3.2);
	float cobaltCatch = smoothstep(0.24, 0.86, cobaltAlign);
	float tiltedFront = tiltAmount * (1.0 - sideMask * 0.55);
	vec3 cobaltLobe = mix(vec3(0.09, 0.24, 0.84), vec3(0.16, 0.38, 0.96), smoothstep(0.45, 0.92, cobaltCatch));
	if (uHasCustomEnv != 0 && renderState.globalEnvironment && !material.ignoreIbl) {
		vec3 rotCrispR = envReflectDir * environmentMatrix;
		float crispMono = 0.0;
		float glossBlend = smoothstep(0.15, 0.35, effectiveRough);
		float crispLod = mix(min(effectiveRough * 1.4 + 0.28, 0.55), clamp(effectiveRough * 1.4 + 0.28, 0.28, 2.2), glossBlend);
		vec3 crispCol = sample_custom_env_lod(rotCrispR, crispLod, flatFrontMask, crispMono) * material.environmentMultiplier;
		customIsMono = crispMono;
		vec3 customCol = crispCol;
		if (glossBlend > 0.01 && crispMono > 0.01) {
			vec3 broadEnvDir = normalize(reflectDirection + vec3(base_worldPosition.x * 0.14, base_worldPosition.y * 0.12, 0.0) * (0.15 + 0.85 * flatFrontMask));
			vec3 rotBroadR = broadEnvDir * environmentMatrix;
			float broadMono = 0.0;
			float broadLod = clamp(1.8 + effectiveRough * 1.1, 1.2, 3.2);
			vec3 broadCol = sample_custom_env_lod(rotBroadR, broadLod, flatFrontMask, broadMono) * material.environmentMultiplier;
			customIsMono = clamp(max(broadMono, crispMono), 0.0, 1.0);
			float crispLuma = dot(crispCol, vec3(0.2126, 0.7152, 0.0722));
			float crispSheen = smoothstep(0.22, 0.78, crispLuma);
			vec3 monoCoat = broadCol * mix(0.46, 0.68, flatFrontMask) + crispCol * (0.36 + 0.36 * crispSheen);
			customCol = mix(crispCol, monoCoat, customIsMono * glossBlend);
		}
		float tiltedShadow = tiltedFront * (1.0 - cobaltCatch) * customIsMono;
		vec3 gunmetalShadow = vec3(0.060, 0.068, 0.086);
		customCol = mix(customCol, max(customCol * 0.55, gunmetalShadow), tiltedShadow * 0.75);
		float cobaltMixAmt = tiltedFront * cobaltCatch * customIsMono * mix(0.32, 0.46, metParam);
		customCol = mix(customCol, cobaltLobe * (0.58 + 0.44 * cobaltCatch), cobaltMixAmt);
		pbrEnvColor = vec4(customCol, 1.0);
		dynamicReflection = vec4(0.0);
	} else if (uStudioProcedural != 0 && renderState.globalEnvironment && !material.ignoreIbl) {
		vec3 rotR = envReflectDir * environmentMatrix;
		vec3 studioCol = sample_studio_env(rotR, effectiveRough, uStudioPreset) * material.environmentMultiplier;
		float cobaltMixAmt = tiltedFront * cobaltCatch * mix(0.45, 0.72, metParam);
		studioCol = mix(studioCol, max(studioCol * vec3(0.68, 0.82, 1.15), cobaltLobe * (0.50 + 0.50 * cobaltCatch)), cobaltMixAmt);
		pbrEnvColor = vec4(studioCol, 1.0);
		dynamicReflection = vec4(0.0);
	} else {
		pbrEnvColor = get_pbr_color(envReflectDir, pbrLod, false, dynamicReflection);
	}
	if (sideMask > 0.01 && metParam > 0.5) {
		vec3 wallObsidian = mix(vec3(0.048, 0.058, 0.088), vec3(0.058, 0.064, 0.078), customIsMono);
		float wallSpecKey = pow(max(dot(normal, studioKeyDir), 0.0), 5.0);
		float wallSpecRim = pow(max(dot(normal, studioRimDir), 0.0), 6.0);
		float wallFresnel = pow(clamp(1.0 - ndv, 0.0, 1.0), 2.2);
		vec3 wallRimCol = mix(vec3(0.141, 0.345, 0.941), vec3(0.46, 0.54, 0.70), customIsMono * 0.75);
		vec3 wallChrome = vec3(0.44, 0.52, 0.68) * wallSpecKey + wallRimCol * wallSpecRim * (0.45 + 0.55 * wallFresnel);
		vec3 wallTarget = max(pbrEnvColor.rgb * 0.52, wallObsidian) + wallChrome * 0.42;
		pbrEnvColor.rgb = mix(pbrEnvColor.rgb, wallTarget, sideMask * mix(0.20, 0.76, max(customIsMono, float(uStudioProcedural != 0))));
	}
	specularLight += pbrEnvColor * pbrCoeff.z;

	float reflectionInfluence = mix(1.0, totalDiffuse, render.shadow.reflectionInfluence);

	// Diffuse component strictly obeys metallic energy conservation: baseColor * (1.0 - metallic)
	float wallAo = mix(1.0, 0.45 + 0.55 * smoothstep(-0.25, 0.55, normal.z), sideMask);
	if (uHasCustomEnv != 0 && renderState.globalEnvironment && !material.ignoreIbl) {
		float dummyDiffMono = 0.0;
		diffuseLight.rgb += sample_custom_env(normal * environmentMatrix, 0.85, 1.0, dummyDiffMono) * 0.25 * nonMetal * material.environmentMultiplier * reflectionInfluence;
	} else if (uStudioProcedural != 0 && renderState.globalEnvironment && !material.ignoreIbl) {
		diffuseLight.rgb += sample_studio_env(normal * environmentMatrix, 0.85, uStudioPreset) * 0.16 * nonMetal * material.environmentMultiplier * reflectionInfluence;
	} else {
		diffuseLight += get_ibl_texture_color(normal * environmentMatrix, 6.0) * 0.25 * nonMetal * material.environmentMultiplier * reflectionInfluence;
	}
	diffuseLight.rgb *= diffuseColor.rgb * nonMetal * wallAo;
	diffuseLight *= get_occlusion_texture_color();

	// Refraction component
	vec4 dynamicRefraction;
	vec4 refractionLight = get_pbr_color(refractDirection, pbrLod, true, dynamicRefraction) * material.refractColor;
	vec4 refractAmount = min(vec4(1.0), render.mixer.refract * material.refractAmount * mix(vec4(1.0), reflectTexture, material.refractSpecularInfluence));

	refractionLight *= reflectionInfluence;
	specularLight *= reflectionInfluence;
	dynamicReflection *= reflectionInfluence * metallicAmount;

	vec3 diffWeight = max(vec3(0.0), vec3(1.0) - fresnelTerm) * nonMetal;
	vec3 specOut = specularLight.rgb * metallicAmount.rgb;
	vec3 combined = mix(diffuseLight.rgb * pbrCoeff.x, refractionLight.rgb * pbrCoeff.y, refractAmount.rgb) * diffWeight + specOut;

	// Neutral dark charcoal-pewter front-face floor + crisp flatSafe cap
	float monoStudioActive = max(customIsMono, float(uHasCustomEnv == 0 && uStudioProcedural != 0));
	float domeSweep = clamp(0.5 + 0.5 * (-reflectDirection.x * 0.45 + reflectDirection.y * 0.65 - base_worldPosition.x * 0.22 + base_worldPosition.y * 0.28), 0.0, 1.0);
	float softboxCurve = smoothstep(0.15, 0.85, domeSweep);
	vec3 solidTitaniumFloor = mix(vec3(0.058, 0.062, 0.074), vec3(0.118, 0.126, 0.146), softboxCurve);
	combined = max(combined, solidTitaniumFloor * flatFrontMask * metParam * monoStudioActive);
	float flatClampMask = flatFrontMask * (1.0 - tiltAmount * 0.45) * metParam * monoStudioActive;
	vec3 flatSafe = min(combined, vec3(0.46)) + max(combined - vec3(0.46), vec3(0.0)) * 0.20;
	flatSafe = min(flatSafe, vec3(0.55));
	combined = mix(combined, flatSafe, flatClampMask);

	// True directional bevel specular & reflection catch (shadow half stays dark 0.07-0.14, lit corners spike 0.85-1.30)
	float edgeMask = bevelMask;
	float rimFresnel = pow(max(1.0 - ndv, 1e-4), 2.1);
	vec3 hKey = normalize(studioKeyDir + eyeDirection);
	vec3 hRim = normalize(studioRimDir + eyeDirection);
	vec3 hFill = normalize(studioFillDir + eyeDirection);
	float ndotlKey = dot(normal, studioKeyDir);
	float ndotlRim = dot(normal, studioRimDir);
	float ndotlFill = dot(normal, studioFillDir);
	float keyWrap = smoothstep(0.42, 0.92, ndotlKey);
	float rimWrap = smoothstep(0.42, 0.92, ndotlRim);
	float fillWrap = smoothstep(0.48, 0.94, ndotlFill);
	float specExp = mix(50.0, 16.0, effectiveRough);
	float bevelSpecKey = pow(max(dot(normal, hKey), 0.0), specExp) * smoothstep(0.10, 0.55, ndotlKey);
	float bevelSpecRim = pow(max(dot(normal, hRim), 0.0), specExp * 0.78) * smoothstep(0.10, 0.55, ndotlRim);
	float bevelSpecFill = pow(max(dot(normal, hFill), 0.0), specExp * 0.85) * smoothstep(0.15, 0.60, ndotlFill);
	float dirBevelCatch = clamp(keyWrap * 0.95 + rimWrap * 0.85 + fillWrap * 0.32, 0.0, 1.0);

	float specLumaBevel = dot(material.specularColor.rgb, vec3(0.2126, 0.7152, 0.0722));
	float warmBevel = clamp((material.specularColor.r - material.specularColor.b) * 1.5, 0.0, 1.0);
	float rimPeak = clamp(bevelSpecRim + rimFresnel * 0.45, 0.0, 1.0);
	vec3 silverGlintCol = mix(vec3(0.847, 0.894, 1.000), vec3(0.95, 0.97, 1.00), customIsMono * clamp(bevelSpecKey + rimFresnel * 0.35, 0.0, 1.0));
	vec3 platinumShoulder = mix(vec3(0.84, 0.88, 0.96), vec3(0.46, 0.62, 0.94), 0.18 * (1.0 - smoothstep(0.25, 0.80, rimPeak)));
	vec3 cobaltGlintCol = mix(platinumShoulder, vec3(0.95, 0.97, 1.00), rimPeak);
	vec3 warmTintCol = material.specularColor.rgb / max(specLumaBevel, 0.25);
	silverGlintCol = mix(silverGlintCol, warmTintCol, warmBevel * 0.65);
	cobaltGlintCol = mix(cobaltGlintCol, warmTintCol, warmBevel * 0.65);

	vec3 dirBevelLight = silverGlintCol * (keyWrap * 0.48 + bevelSpecKey * 1.15 + bevelSpecFill * 0.38)
	                   + cobaltGlintCol * (rimWrap * 0.44 + bevelSpecRim * 1.05);
	if (uHasCustomEnv != 0 && renderState.globalEnvironment && !material.ignoreIbl) {
		vec3 rotR = envReflectDir * environmentMatrix;
		float dummyRimMono = 0.0;
		vec3 envRim = sample_custom_env_lod(rotR, clamp(effectiveRough * 0.45 + 0.18, 0.18, 1.2), 0.0, dummyRimMono) * material.environmentMultiplier;
		float envRimLuma = dot(envRim, vec3(0.2126, 0.7152, 0.0722));
		float envBandCatch = smoothstep(0.18, 0.64, envRimLuma) * (0.28 + 0.72 * dirBevelCatch);
		vec3 monoBevel = dirBevelLight * (0.78 + 0.42 * rimFresnel) + max(envRim, silverGlintCol * 0.72) * envBandCatch * 0.85;
		vec3 blueLayerBevel = envRim * (0.35 + 0.65 * dirBevelCatch) + silverGlintCol * (bevelSpecKey * 0.55 + bevelSpecFill * 0.25);
		vec3 customRim = min(mix(blueLayerBevel, monoBevel, customIsMono), vec3(1.30));
		combined += customRim * edgeMask * mix(0.45, 0.96, metParam);
	} else {
		vec3 studioBevel = min(dirBevelLight * (0.82 + 0.46 * rimFresnel), vec3(1.30));
		combined += studioBevel * edgeMask * mix(0.45, 0.96, metParam);
	}

	// Cap extreme single-pixel corner spikes before tonemapping so stacked Glow never blooms pinpoint white dots
	vec3 preTone = min(max(combined, vec3(0.0)), vec3(1.15)) + max(combined - vec3(1.15), vec3(0.0)) * 0.25;
	preTone = min(preTone, vec3(1.45));
	vec3 toneMapped = aces_filmic_tonemap(preTone);
	return vec4(toneMapped, 1.0);
}


uniform sampler2D ambientOcclusionSampler;

float get_ambient_occlusion(vec4 emissiveCoeff, vec4 diffuseLight, vec4 ambientLight, float fogOpacity, out vec4 aoColor)
{
	if (!render.ao.enabled || !renderState.ambientOcclusion)
	{
		aoColor = vec4(1.0);
		return 1.0;
	}

	float emissiveAmount = clamp((emissiveCoeff.x + emissiveCoeff.y + emissiveCoeff.z) / 3.0, 0.0, 1.0);
	float diffuseAmount = clamp((diffuseLight.x + diffuseLight.y + diffuseLight.z) / 3.0, 0.0, 1.0);

	float aoAmount = 1.0 - texelFetch(ambientOcclusionSampler, ivec2(gl_FragCoord.xy * viewportScale + viewportOffset), 0).r;

	aoAmount += (aoAmount * aoAmount * aoAmount * (aoAmount * (aoAmount * 6.0 - 15.0) + 10.0) - aoAmount) * render.ao.contrast;
	
	aoAmount *= 1.0 - emissiveAmount * (1.0 - render.ao.emissiveInfluence);
	aoAmount *= max(0.0, 1.0 - max(0.0, diffuseAmount - 0.5) * render.ao.lightInfluence);
	aoAmount *= 1.0 - fogOpacity * render.ao.fogInfluence;
	
	float ambientOcclusion = 1.0 - clamp(aoAmount * material.ambientOcclusionAmount, 0.0, 1.0);

	// color
	vec4 tintAoColor = mix(vec4(0.0), render.ao.color * 0.5, min(1.0, ambientOcclusion * 2.0));		// bottom gradient
	tintAoColor = mix(tintAoColor, render.ao.color, max(0.0, ambientOcclusion * 2.0 - 1.0));		// top gradient

    aoColor = mix(tintAoColor, render.ao.color, render.ao.colorMode);

	return ambientOcclusion;
}

vec4 apply_matte(float alphaDiffuse, vec4 dynamicReflection, vec4 aoColor, float ambientOcclusion, float shadow, vec4 fragmentColor)
{
	// matte alpha
	fragmentColor = mix(aoColor, fragmentColor, ambientOcclusion);

	float alphaMatte = mix(1.0 - material.matteShadow, alphaDiffuse, material.matteUseDiffuseAlpha);

	float finalOpacity = alphaMatte;
	fragmentColor *= alphaMatte;

	// matte shadow
	vec4 matteShadowColor = mix(aoColor, render.matteShadow.shadowTint * shadow, ambientOcclusion);
	float matteShadow = ((1.0 - ambientOcclusion) + shadow * ambientOcclusion) * material.matteShadow;

	// blend matte shadow and alpha
	fragmentColor += matteShadowColor * matteShadow * (1.0 - finalOpacity);
	finalOpacity += matteShadow * (1.0 - finalOpacity);

	// matte reflection
	float reflectionMatte = 1.0 - material.matteReflection * (1.0 - material.matteUseDiffuseAlpha) * (1.0 - material.matteShadow);

	finalOpacity *= reflectionMatte;
	fragmentColor *= reflectionMatte;

	float dynamicReflectionOpacity = material.matteReflection * (1.0 - finalOpacity);

	fragmentColor = fragmentColor * (1.0 - dynamicReflectionOpacity * dynamicReflection.a) + dynamicReflection * dynamicReflectionOpacity;
	//fragmentColor = mix(fragmentColor, dynamicReflection, material.matteReflection * (1.0 - finalOpacity) * dynamicReflection.a);

	finalOpacity = mix(finalOpacity, 1.0, material.matteReflection * dynamicReflection.a);

	//
	return vec4(fragmentColor.rgb, finalOpacity * material.opacity * modelColor.a);
}



void clip_plane()
{
	if (!renderState.clipPlane || dot(base_worldPosition.xyz, clipPlane.xyz) + clipPlane.w > 0.0)
		return;

	discard;
}



uniform vec4 saidaBgColor;
uniform bool saidaGammaCorrect;
uniform float saidaGamma, saidaHighlightCompression;

vec4 saida_071(vec4 color)
{
	float alpha = min(1.0, color.a);

	if (saidaBgColor.a > 0.0)
		color = vec4(color.rgb * alpha + saidaBgColor.rgb * (1.0 - alpha), 1.0);

	if (saidaHighlightCompression > 0.0)
	{
		vec3 compressedColor = log(max(vec3(0.0), color.rgb - vec3(0.5)) * 4.0 + vec3(1.0)) * (1.0 / 4.0) + min(vec3(0.5), color.rgb);
		color.rgb = mix(color.rgb, compressedColor, saidaHighlightCompression);
	}

	if (saidaGammaCorrect)
		color.rgb = safe_pow3(color.rgb, vec3(saidaGamma));

	return color;
}

out vec4 fragData[1];

void main()
{
	clip_plane();

	vec3 normal = get_normal();

	vec3 eyeDirection = normalize(eyePosition - base_worldPosition.xyz);

	float incident = clamp(dot(normal, eyeDirection), 0.0, 1.0);

	vec4 diffuseColor = get_diffuse_texture_color() * material.diffuseColor * modelColor;

	vec4 dynamicReflection;

	float shadow;
	vec4 pbrColor = calculate_pbr(diffuseColor, normal, eyeDirection, shadow, dynamicReflection, vec4(1.0));

	vec4 emissiveCoeff = get_emissive_color(incident, diffuseColor);

	vec4 finalColor = pbrColor + emissiveCoeff;

	float fogOpacity = get_fog_opacity();

	vec4 fragmentColor = mix(finalColor, render.fog.color, fogOpacity);
	fragmentColor.a = diffuseColor.a;

	dynamicReflection = mix(dynamicReflection, render.fog.color, fogOpacity);

	vec4 aoColor;
	float ambientOcclusion = get_ambient_occlusion(emissiveCoeff, pbrColor, ambientLights * render.mixer.ambient * material.ambientAmount, fogOpacity, aoColor);

	fragmentColor = apply_matte(diffuseColor.a, dynamicReflection, aoColor, ambientOcclusion, shadow, fragmentColor);

	fragmentColor = apply_wireframe_rendering(fragmentColor, fogOpacity, incident);

	if (renderState.blendOpacity)
	{
		fragmentColor.a *= min(1.0, max(fragmentColor.r, max(fragmentColor.g, fragmentColor.b)));
		if (fragmentColor.a > 0.0)
			fragmentColor.rgb /= fragmentColor.a;
	}
 
	fragData[0] = saida_071(fragmentColor);
}
