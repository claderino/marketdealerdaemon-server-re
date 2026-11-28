-- ===========================================================
-- Title		:	usp_SearchItemByDataID_SalePrice
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2012-01-04
-- Description	:	DataID·Î Item °Ë»ö / ÆÇ¸Å°¡°Ý º°
-- ===========================================================
CREATE PROCEDURE dbo.usp_SearchItemByDataID_SalePrice
(
	@SearcherPCID		BIGINT,
	@SearchCount		INT,
	@SearchType			TINYINT,
	@OrderType			TINYINT,
	@SaleType			TINYINT,
	@DataID				INT,
	@SalePrice			BIGINT,
	@IndexID			BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SearcherPCID, -1) <= 0
				OR	ISNULL(@SearchCount, -1) <= 0
				OR	ISNULL(@SearchType, 0) NOT IN (1, 2, 3)
				OR	ISNULL(@OrderType, 0) NOT IN (1, 2)
				OR	ISNULL(@SaleType, 0) = 0
				OR	ISNULL(@DataID, -1) <= 0
				OR	(@SearchType IN (2, 3) AND (ISNULL(@SalePrice, -1) <= 0 OR ISNULL(@IndexID, -1) <= 0))	)
			RAISERROR(N'invalid parameter, searcherPcId:0x%I64X, searchCount:%d, searchType:%d, orderType:%d, saleType:%d, dataId:%d, salePrice:%I64d, indexId:0x%I64X', 16, @ERR_FAILURE,
											@SearcherPCID, @SearchCount, @SearchType, @OrderType, @SaleType, @DataID, @SalePrice, @IndexID);
		
		BEGIN
			IF	(@SearchType = 1)	BEGIN
				IF	(@OrderType = 1)	BEGIN
					-- First, Asc
					SELECT	[Index].SaleType,
							[Index].DataID,
							[Index].SalePrice,
							[Index].UnitPrice,
							[Index].IndexID,
							[Index].SaleID,
							Sale.SaleType,
							Sale.SellerWID,
							Sale.SellerName,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.BidUnitPrice,
							Sale.TopBidPrice,
							CASE Sale.SellerPCID				WHEN @SearcherPCID	THEN 1 ELSE	0 END	IsSeller,
							CASE ISNULL(Sale.TopBidderPCID, 0)	WHEN @SearcherPCID	THEN 1 ELSE 0 END	IsTopBidder,
							CASE ISNULL(Bid.BidderPCID, 0)		WHEN @SearcherPCID	THEN 1 ELSE 0 END	BidExistence,
							Bid.BidID SearcherBidID,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleType,
										DataID,
										SalePrice,
										UnitPrice,
										IndexID,
										SaleID
								FROM	dbo.IndexForSearch
								WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_SalePrice_IndexID))
								WHERE	SaleType	= @SaleType
								AND		DataID		= @DataID
								ORDER BY SaleType ASC, DataID ASC, SalePrice ASC, IndexID ASC
							)	[Index]
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										SaleType,
										SellerWID,
										SellerPCID,
										SellerName,
										SalePrice,
										UnitPrice,
										BidUnitPrice,
										TopBidderPCID,
										TopBidPrice,
										SaleStatus,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED)
							)	Sale
							ON	Sale.SaleID		= [Index].SaleID
							AND	Sale.SaleStatus	= 2		-- ÆÇ¸Å Áß
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID = [Index].SaleID
							LEFT OUTER LOOP JOIN
							(
								SELECT	BidID,
										SaleID,
										BidderPCID,
										BidStatus
								FROM	dbo.Bid
								WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
							)	Bid
							ON	Bid.SaleID		= [Index].SaleID
							AND	Bid.BidStatus	IN (1, 2)
							AND	Bid.BidderPCID	= @SearcherPCID
					ORDER BY [Index].SaleType ASC, [Index].DataID ASC, [Index].SalePrice ASC, [Index].IndexID ASC;
				END
				ELSE IF (@OrderType = 2)	BEGIN
					-- First, Desc
					SELECT	[Index].SaleType,
							[Index].DataID,
							[Index].SalePrice,
							[Index].UnitPrice,
							[Index].IndexID,
							[Index].SaleID,
							Sale.SaleType,
							Sale.SellerWID,
							Sale.SellerName,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.BidUnitPrice,
							Sale.TopBidPrice,
							CASE Sale.SellerPCID				WHEN @SearcherPCID	THEN 1 ELSE	0 END	IsSeller,
							CASE ISNULL(Sale.TopBidderPCID, 0)	WHEN @SearcherPCID	THEN 1 ELSE 0 END	IsTopBidder,
							CASE ISNULL(Bid.BidderPCID, 0)		WHEN @SearcherPCID	THEN 1 ELSE 0 END	BidExistence,
							Bid.BidID SearcherBidID,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleType,
										DataID,
										SalePrice,
										UnitPrice,
										IndexID,
										SaleID
								FROM	dbo.IndexForSearch
								WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_SalePrice_IndexID))
								WHERE	SaleType	= @SaleType
								AND		DataID		= @DataID
								ORDER BY SaleType DESC, DataID DESC, SalePrice DESC, IndexID DESC
							)	[Index]
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										SaleType,
										SellerWID,
										SellerPCID,
										SellerName,
										SalePrice,
										UnitPrice,
										BidUnitPrice,
										TopBidderPCID,
										TopBidPrice,
										SaleStatus,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED)
							)	Sale
							ON	Sale.SaleID		= [Index].SaleID
							AND	Sale.SaleStatus	= 2		-- ÆÇ¸Å Áß
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID = [Index].SaleID
							LEFT OUTER LOOP JOIN
							(
								SELECT	BidID,
										SaleID,
										BidderPCID,
										BidStatus
								FROM	dbo.Bid
								WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
							)	Bid
							ON	Bid.SaleID		= [Index].SaleID
							AND	Bid.BidStatus	IN (1, 2)
							AND	Bid.BidderPCID	= @SearcherPCID
					ORDER BY [Index].SaleType DESC, [Index].DataID DESC, [Index].SalePrice DESC, [Index].IndexID DESC;
				END
			END
			ELSE IF (@SearchType = 2)	BEGIN
				IF	(@OrderType = 1)	BEGIN
					-- Next, Asc
					SELECT	[Index].SaleType,
							[Index].DataID,
							[Index].SalePrice,
							[Index].UnitPrice,
							[Index].IndexID,
							[Index].SaleID,
							Sale.SaleType,
							Sale.SellerWID,
							Sale.SellerName,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.BidUnitPrice,
							Sale.TopBidPrice,
							CASE Sale.SellerPCID				WHEN @SearcherPCID	THEN 1 ELSE	0 END	IsSeller,
							CASE ISNULL(Sale.TopBidderPCID, 0)	WHEN @SearcherPCID	THEN 1 ELSE 0 END	IsTopBidder,
							CASE ISNULL(Bid.BidderPCID, 0)		WHEN @SearcherPCID	THEN 1 ELSE 0 END	BidExistence,
							Bid.BidID SearcherBidID,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleType,
										DataID,
										SalePrice,
										UnitPrice,
										IndexID,
										SaleID
								FROM	dbo.IndexForSearch
								WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_SalePrice_IndexID))
								WHERE	SaleType	= @SaleType
								AND		DataID		= @DataID
								AND		(	(SalePrice = @SalePrice AND IndexID > @IndexID)
											OR	(SalePrice > @SalePrice)	)
								ORDER BY SaleType ASC, DataID ASC, SalePrice ASC, IndexID ASC
							)	[Index]
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										SaleType,
										SellerWID,
										SellerPCID,
										SellerName,
										SalePrice,
										UnitPrice,
										BidUnitPrice,
										TopBidderPCID,
										TopBidPrice,
										SaleStatus,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED)
							)	Sale
							ON	Sale.SaleID		= [Index].SaleID
							AND	Sale.SaleStatus	= 2		-- ÆÇ¸Å Áß
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= [Index].SaleID
							LEFT OUTER LOOP JOIN
							(
								SELECT	BidID,
										SaleID,
										BidderPCID,
										BidStatus
								FROM	dbo.Bid
								WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
							)	Bid
							ON	Bid.SaleID		= [Index].SaleID
							AND	Bid.BidStatus	IN (1, 2)
							AND	Bid.BidderPCID	= @SearcherPCID
					ORDER BY [Index].SaleType ASC, [Index].DataID ASC, [Index].SalePrice ASC, [Index].IndexID ASC;
				END
				ELSE IF (@OrderType = 2)	BEGIN
					-- Next, Desc
					SELECT	[Index].SaleType,
							[Index].DataID,
							[Index].SalePrice,
							[Index].UnitPrice,
							[Index].IndexID,
							[Index].SaleID,
							Sale.SaleType,
							Sale.SellerWID,
							Sale.SellerName,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.BidUnitPrice,
							Sale.TopBidPrice,
							CASE Sale.SellerPCID				WHEN @SearcherPCID	THEN 1 ELSE	0 END	IsSeller,
							CASE ISNULL(Sale.TopBidderPCID, 0)	WHEN @SearcherPCID	THEN 1 ELSE 0 END	IsTopBidder,
							CASE ISNULL(Bid.BidderPCID, 0)		WHEN @SearcherPCID	THEN 1 ELSE 0 END	BidExistence,
							Bid.BidID SearcherBidID,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleType,
										DataID,
										SalePrice,
										UnitPrice,
										IndexID,
										SaleID
								FROM	dbo.IndexForSearch
								WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_SalePrice_IndexID))
								WHERE	SaleType	= @SaleType
								AND		DataID		= @DataID
								AND		(	(SalePrice = @SalePrice AND IndexID < @IndexID)
											OR	(SalePrice < @SalePrice)	)
								ORDER BY SaleType DESC, DataID DESC, SalePrice DESC, IndexID DESC
							)	[Index]
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										SaleType,
										SellerWID,
										SellerPCID,
										SellerName,
										SalePrice,
										UnitPrice,
										BidUnitPrice,
										TopBidderPCID,
										TopBidPrice,
										SaleStatus,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED)
							)	Sale
							ON	Sale.SaleID		= [Index].SaleID
							AND	Sale.SaleStatus	= 2		-- ÆÇ¸Å Áß
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= [Index].SaleID
							LEFT OUTER LOOP JOIN
							(
								SELECT	BidID,
										SaleID,
										BidderPCID,
										BidStatus
								FROM	dbo.Bid
								WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
							)	Bid
							ON	Bid.SaleID		= [Index].SaleID
							AND	Bid.BidStatus	IN (1, 2)
							AND	Bid.BidderPCID	= @SearcherPCID
					ORDER BY [Index].SaleType DESC, [Index].DataID DESC, [Index].SalePrice DESC, [Index].IndexID DESC;
				END
			END
			ELSE IF (@SearchType = 3)	BEGIN
				IF	(@OrderType = 1)	BEGIN
					-- Prev, Asc
					SELECT	[Index].SaleType,
							[Index].DataID,
							[Index].SalePrice,
							[Index].UnitPrice,
							[Index].IndexID,
							[Index].SaleID,
							Sale.SaleType,
							Sale.SellerWID,
							Sale.SellerName,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.BidUnitPrice,
							Sale.TopBidPrice,
							CASE Sale.SellerPCID				WHEN @SearcherPCID	THEN 1 ELSE	0 END	IsSeller,
							CASE ISNULL(Sale.TopBidderPCID, 0)	WHEN @SearcherPCID	THEN 1 ELSE 0 END	IsTopBidder,
							CASE ISNULL(Bid.BidderPCID, 0)		WHEN @SearcherPCID	THEN 1 ELSE 0 END	BidExistence,
							Bid.BidID SearcherBidID,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleType,
										DataID,
										SalePrice,
										UnitPrice,
										IndexID,
										SaleID
								FROM	dbo.IndexForSearch
								WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_SalePrice_IndexID))
								WHERE	SaleType	= @SaleType
								AND		DataID		= @DataID
								AND		(	(SalePrice = @SalePrice AND IndexID < @IndexID)
											OR	(SalePrice < @SalePrice)	)
								ORDER BY SaleType DESC, DataID DESC, SalePrice DESC, IndexID DESC
							)	[Index]
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										SaleType,
										SellerWID,
										SellerPCID,
										SellerName,
										SalePrice,
										UnitPrice,
										BidUnitPrice,
										TopBidderPCID,
										TopBidPrice,
										SaleStatus,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED)
							)	Sale
							ON	Sale.SaleID		= [Index].SaleID
							AND	Sale.SaleStatus	= 2		-- ÆÇ¸Å Áß
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= [Index].SaleID
							LEFT OUTER LOOP JOIN
							(
								SELECT	BidID,
										SaleID,
										BidderPCID,
										BidStatus
								FROM	dbo.Bid
								WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
							)	Bid
							ON	Bid.SaleID		= [Index].SaleID
							AND	Bid.BidStatus	IN (1, 2)
							AND	Bid.BidderPCID	= @SearcherPCID
					ORDER BY [Index].SaleType DESC, [Index].DataID DESC, [Index].SalePrice DESC, [Index].IndexID DESC;
				END
				ELSE IF (@OrderType = 2)	BEGIN
					-- Prev, Desc
					SELECT	[Index].SaleType,
							[Index].DataID,
							[Index].SalePrice,
							[Index].UnitPrice,
							[Index].IndexID,
							[Index].SaleID,
							Sale.SaleType,
							Sale.SellerWID,
							Sale.SellerName,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.BidUnitPrice,
							Sale.TopBidPrice,
							CASE Sale.SellerPCID				WHEN @SearcherPCID	THEN 1 ELSE	0 END	IsSeller,
							CASE ISNULL(Sale.TopBidderPCID, 0)	WHEN @SearcherPCID	THEN 1 ELSE 0 END	IsTopBidder,
							CASE ISNULL(Bid.BidderPCID, 0)		WHEN @SearcherPCID	THEN 1 ELSE 0 END	BidExistence,
							Bid.BidID SearcherBidID,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleType,
										DataID,
										SalePrice,
										UnitPrice,
										IndexID,
										SaleID
								FROM	dbo.IndexForSearch
								WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_SalePrice_IndexID))
								WHERE	SaleType	= @SaleType
								AND		DataID		= @DataID
								AND		(	(SalePrice = @SalePrice AND IndexID > @IndexID)
											OR	(SalePrice > @SalePrice)	)
								ORDER BY SaleType ASC, DataID ASC, SalePrice ASC, IndexID ASC
							)	[Index]
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										SaleType,
										SellerWID,
										SellerPCID,
										SellerName,
										SalePrice,
										UnitPrice,
										BidUnitPrice,
										TopBidderPCID,
										TopBidPrice,
										SaleStatus,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED)
							)	Sale
							ON	Sale.SaleID		= [Index].SaleID
							AND	Sale.SaleStatus	= 2		-- ÆÇ¸Å Áß
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= [Index].SaleID
							LEFT OUTER LOOP JOIN
							(
								SELECT	BidID,
										SaleID,
										BidderPCID,
										BidStatus
								FROM	dbo.Bid
								WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
							)	Bid
							ON	Bid.SaleID		= [Index].SaleID
							AND	Bid.BidStatus	IN (1, 2)
							AND	Bid.BidderPCID	= @SearcherPCID
					ORDER BY [Index].SaleType ASC, [Index].DataID ASC, [Index].SalePrice ASC, [Index].IndexID ASC;
				END
			END
		END

		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
